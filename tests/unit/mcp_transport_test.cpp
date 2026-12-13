#include "transport.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <iostream>
#include <istream>
#include <mutex>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <stop_token>
#include <streambuf>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

std::atomic<int> g_failures{0};
std::mutex g_log_mtx;

void check(bool cond, std::string_view expr, int line) {
    if (!cond) {
        g_failures.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard lock(g_log_mtx);
        std::cerr << "FAIL [line " << line << "]: " << expr << '\n';
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

std::string_view to_std_sv(const boost::json::string &s) noexcept {
    return s.empty() ? std::string_view{} : std::string_view(s.data(), s.size());
}

boost::json::string_view to_json_sv(std::string_view sv) noexcept {
    return sv.empty() ? boost::json::string_view{} : boost::json::string_view(sv.data(), sv.size());
}

bool is_str_eq(const boost::json::value *v, std::string_view expected) noexcept {
    return v != nullptr && v->is_string() && to_std_sv(v->as_string()) == expected;
}

bool is_int_eq(const boost::json::value *v, std::int64_t expected) noexcept {
    return v != nullptr && v->is_int64() && v->as_int64() == expected;
}

bool is_bool_eq(const boost::json::value *v, bool expected) noexcept {
    return v != nullptr && v->is_bool() && v->as_bool() == expected;
}

const boost::json::object *as_result_obj(const boost::json::object *msg) noexcept {
    if (msg == nullptr) {
        return nullptr;
    }
    const auto *r = msg->if_contains("result");
    return (r != nullptr) ? r->if_object() : nullptr;
}

int get_error_code(const boost::json::object *msg) noexcept {
    if (msg == nullptr) {
        return 0;
    }
    const auto *err = msg->if_contains("error");
    if (err == nullptr || !err->is_object()) {
        return 0;
    }
    const auto *code = err->as_object().if_contains("code");
    return (code != nullptr && code->is_int64()) ? static_cast<int>(code->as_int64()) : 0;
}

std::string make_line(const boost::json::object &obj) {
    std::string s = boost::json::serialize(obj);
    s.push_back('\n');
    return s;
}

std::string req_line(boost::json::value id, std::string_view method, const boost::json::object *params = nullptr) {
    boost::json::object obj;
    obj.emplace("jsonrpc", "2.0");
    obj.emplace("id", std::move(id));
    obj.emplace("method", to_json_sv(method));
    if (params != nullptr) {
        obj.emplace("params", *params);
    }
    return make_line(obj);
}

std::string notif_line(std::string_view method, const boost::json::object *params = nullptr) {
    boost::json::object obj;
    obj.emplace("jsonrpc", "2.0");
    obj.emplace("method", to_json_sv(method));
    if (params != nullptr) {
        obj.emplace("params", *params);
    }
    return make_line(obj);
}

boost::json::object modern_meta(
    std::string_view version = "2026-07-28",
    bool include_caps = true,
    bool include_info = false) {
    boost::json::object meta;
    meta.emplace("io.modelcontextprotocol/protocolVersion", to_json_sv(version));
    if (include_caps) {
        meta.emplace("io.modelcontextprotocol/clientCapabilities", boost::json::object{});
    }
    if (include_info) {
        boost::json::object info;
        info.emplace("name", "test-client");
        info.emplace("version", "1.0.0");
        meta.emplace("io.modelcontextprotocol/clientInfo", std::move(info));
    }
    return meta;
}

boost::json::object modern_params(
    std::string_view version = "2026-07-28",
    bool include_caps = true,
    bool include_info = false) {
    boost::json::object p;
    p.emplace("_meta", modern_meta(version, include_caps, include_info));
    return p;
}

boost::json::object tool_call_params(
    std::string_view name,
    bool modern,
    const boost::json::object *args = nullptr) {
    boost::json::object p;
    if (modern) {
        p.emplace("_meta", modern_meta());
    }
    p.emplace("name", to_json_sv(name));
    if (args != nullptr) {
        p.emplace("arguments", *args);
    }
    return p;
}

boost::json::array sample_tools() {
    boost::json::array tools;
    for (const char *name : {"echo", "fail_arg", "fail_run", "fail_logic", "slow", "gate", "never_run"}) {
        boost::json::object schema;
        schema.emplace("type", "object");
        boost::json::object t;
        t.emplace("name", name);
        t.emplace("description", "test tool");
        t.emplace("inputSchema", std::move(schema));
        tools.emplace_back(std::move(t));
    }
    return tools;
}

boost::json::object make_text_result(std::string_view text) {
    boost::json::object item;
    item.emplace("type", "text");
    item.emplace("text", to_json_sv(text));
    boost::json::array content;
    content.emplace_back(std::move(item));
    boost::json::object result;
    result.emplace("content", std::move(content));
    return result;
}

std::vector<boost::json::object> parse_output_lines(const std::string &raw) {
    std::vector<boost::json::object> msgs;
    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        CHECK(!line.empty());
        boost::system::error_code ec;
        boost::json::value v = boost::json::parse(to_json_sv(line), ec);
        CHECK(!ec);
        CHECK(v.is_object());
        if (!ec && v.is_object()) {
            msgs.push_back(std::move(v.as_object()));
        }
    }
    return msgs;
}

std::string id_key(const boost::json::value &v) {
    if (v.is_int64()) {
        return "i:" + std::to_string(v.as_int64());
    }
    if (v.is_string()) {
        return "s:" + std::string(to_std_sv(v.as_string()));
    }
    return v.is_null() ? "null" : "other";
}

using MsgMap = std::unordered_map<std::string, boost::json::object>;

MsgMap index_by_id(const std::vector<boost::json::object> &msgs) {
    MsgMap by_id;
    for (const auto &m : msgs) {
        const auto *id = m.if_contains("id");
        CHECK(id != nullptr);
        if (id != nullptr) {
            const std::string key = id_key(*id);
            CHECK(!by_id.contains(key));
            by_id.emplace(key, m);
        }
    }
    return by_id;
}

const boost::json::object *find_msg(const MsgMap &by_id, const std::string &key) {
    const auto it = by_id.find(key);
    return (it != by_id.end()) ? &it->second : nullptr;
}

const boost::json::value *first_text(const boost::json::object *res) noexcept {
    if (res == nullptr) {
        return nullptr;
    }
    const auto *c = res->if_contains("content");
    if (c == nullptr || !c->is_array() || c->as_array().empty()) {
        return nullptr;
    }
    const auto *item = c->as_array().at(0).if_object();
    return (item != nullptr) ? item->if_contains("text") : nullptr;
}

class InPipeBuf : public std::streambuf {
public:
    void push(std::string_view data) {
        {
            std::lock_guard lock(mtx_);
            buf_.insert(buf_.end(), data.begin(), data.end());
        }
        cv_.notify_all();
    }

    void close() {
        {
            std::lock_guard lock(mtx_);
            closed_ = true;
        }
        cv_.notify_all();
    }

protected:
    int_type underflow() override {
        std::unique_lock lock(mtx_);
        cv_.wait(lock, [&] { return !buf_.empty() || closed_; });
        if (buf_.empty()) {
            return traits_type::eof();
        }
        const std::size_t n = std::min(buf_.size(), sizeof(area_));
        for (std::size_t i = 0; i < n; ++i) {
            area_[i] = buf_.front();
            buf_.pop_front();
        }
        setg(area_, area_, area_ + n);
        return traits_type::to_int_type(area_[0]);
    }

private:
    std::mutex mtx_;
    std::condition_variable cv_;
    std::deque<char> buf_;
    bool closed_ = false;
    char area_[4096]{};
};

class OutPipeBuf : public std::streambuf {
public:
    void wait_for_lines(std::size_t count) {
        std::unique_lock lock(mtx_);
        cv_.wait(lock, [&] { return lines_.size() >= count; });
    }

    std::vector<std::string> snapshot_lines() {
        std::lock_guard lock(mtx_);
        return lines_;
    }

    std::size_t flush_count() {
        std::lock_guard lock(mtx_);
        return flushes_;
    }

protected:
    int_type overflow(int_type ch) override {
        if (!traits_type::eq_int_type(ch, traits_type::eof())) {
            const char c = traits_type::to_char_type(ch);
            append(&c, 1);
            return ch;
        }
        return traits_type::not_eof(ch);
    }

    std::streamsize xsputn(const char *s, std::streamsize count) override {
        if (count <= 0) {
            return 0;
        }
        append(s, static_cast<std::size_t>(count));
        return count;
    }

    int sync() override {
        {
            std::lock_guard lock(mtx_);
            ++flushes_;
        }
        cv_.notify_all();
        return 0;
    }

private:
    void append(const char *s, std::size_t count) {
        bool added = false;
        {
            std::lock_guard lock(mtx_);
            for (std::size_t i = 0; i < count; ++i) {
                if (s[i] == '\n') {
                    lines_.push_back(std::move(partial_));
                    partial_.clear();
                    added = true;
                } else {
                    partial_.push_back(s[i]);
                }
            }
        }
        if (added) {
            cv_.notify_all();
        }
    }

    std::mutex mtx_;
    std::condition_variable cv_;
    std::string partial_;
    std::vector<std::string> lines_;
    std::size_t flushes_ = 0;
};

void test_modern_stateless() {
    const auto tools = sample_tools();
    const glyphometry::mcp::Handler handler = [](std::string_view name, const boost::json::object &args, std::stop_token) {
        if (name == "echo") {
            auto res = make_text_result(args.empty() ? "empty" : boost::json::serialize(args));
            res.emplace("structuredContent", args);
            return res;
        }
        throw std::runtime_error("unexpected");
    };

    const auto p_modern = modern_params();
    const auto p_discover_info = modern_params("2026-07-28", true, true);
    const auto p_unknown_ver = modern_params("2099-01-01", true, false);
    const auto p_no_caps = modern_params("2026-07-28", false, false);
    boost::json::object args_kv;
    args_kv.emplace("k", "v");
    const auto p_call_a = tool_call_params("echo", true, &args_kv);
    const auto p_call_b = tool_call_params("echo", true);

    boost::json::object p_bad_caps;
    p_bad_caps.emplace("_meta", boost::json::object{
        {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
        {"io.modelcontextprotocol/clientCapabilities", "bad"}});
    boost::json::object p_bad_info;
    p_bad_info.emplace("_meta", boost::json::object{
        {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
        {"io.modelcontextprotocol/clientCapabilities", boost::json::object{}},
        {"io.modelcontextprotocol/clientInfo", 123}});
    boost::json::object p_bad_meta;
    p_bad_meta.emplace("_meta", "bad");
    boost::json::object p_caps_only;
    p_caps_only.emplace("_meta", boost::json::object{
        {"io.modelcontextprotocol/clientCapabilities", boost::json::object{}}});

    std::string in_data;
    in_data += req_line(1, "server/discover");
    in_data += req_line(2, "server/discover", &p_discover_info);
    in_data += req_line(3, "ping", &p_modern);
    in_data += req_line(4, "tools/list", &p_modern);
    in_data += req_line("call-a", "tools/call", &p_call_a);
    in_data += req_line("call-b", "tools/call", &p_call_b);
    in_data += req_line(7, "tools/list", &p_unknown_ver);
    in_data += req_line(8, "tools/list", &p_no_caps);
    in_data += req_line(9, "ping", &p_bad_caps);
    in_data += req_line(10, "ping", &p_bad_info);
    in_data += req_line(11, "ping", &p_bad_meta);
    in_data += req_line(12, "ping", &p_caps_only);

    std::istringstream in(in_data);
    std::ostringstream out;
    CHECK(glyphometry::mcp::serve(in, out, tools, handler) == 0);

    const auto msgs = parse_output_lines(out.str());
    CHECK(msgs.size() == 12U);
    const auto by_id = index_by_id(msgs);

    for (int id : {1, 2}) {
        const auto *r = as_result_obj(find_msg(by_id, "i:" + std::to_string(id)));
        CHECK(r != nullptr);
        if (r != nullptr) {
            CHECK(is_str_eq(r->if_contains("resultType"), "complete"));
            const auto *sv = r->if_contains("supportedVersions");
            CHECK(sv != nullptr && sv->is_array() && sv->as_array().size() == 3U);
            const auto *caps = r->if_contains("capabilities");
            CHECK(caps != nullptr && caps->is_object() && caps->as_object().contains("tools"));
            const auto *meta = r->if_contains("_meta");
            CHECK(meta != nullptr && meta->is_object());
            if (meta != nullptr && meta->is_object()) {
                const auto *si = meta->as_object().if_contains("io.modelcontextprotocol/serverInfo");
                CHECK(si != nullptr && si->is_object());
                if (si != nullptr && si->is_object()) {
                    CHECK(is_str_eq(si->as_object().if_contains("name"), "glyphometry"));
                    CHECK(is_str_eq(si->as_object().if_contains("version"), GLYPHOMETRY_VERSION_STRING));
                }
            }
        }
    }

    const auto *r3 = as_result_obj(find_msg(by_id, "i:3"));
    CHECK(r3 != nullptr && is_str_eq(r3->if_contains("resultType"), "complete"));

    const auto *r4 = as_result_obj(find_msg(by_id, "i:4"));
    CHECK(r4 != nullptr && is_str_eq(r4->if_contains("resultType"), "complete"));
    CHECK(r4 != nullptr && r4->if_contains("tools") != nullptr &&
          r4->at("tools").is_array() && r4->at("tools").as_array().size() == tools.size());

    const auto *ra = as_result_obj(find_msg(by_id, "s:call-a"));
    CHECK(ra != nullptr && is_str_eq(ra->if_contains("resultType"), "complete"));
    CHECK(ra != nullptr && ra->if_contains("structuredContent") != nullptr &&
          ra->at("structuredContent").is_object() &&
          is_str_eq(ra->at("structuredContent").as_object().if_contains("k"), "v"));

    const auto *rb = as_result_obj(find_msg(by_id, "s:call-b"));
    CHECK(rb != nullptr && is_str_eq(rb->if_contains("resultType"), "complete"));
    CHECK(is_str_eq(first_text(rb), "empty"));

    const auto *m7 = find_msg(by_id, "i:7");
    CHECK(get_error_code(m7) == -32022);
    if (m7 != nullptr) {
        const auto *data = m7->at("error").as_object().if_contains("data");
        CHECK(data != nullptr && data->is_object());
        if (data != nullptr && data->is_object()) {
            CHECK(is_str_eq(data->as_object().if_contains("requested"), "2099-01-01"));
            const auto *sup = data->as_object().if_contains("supported");
            CHECK(sup != nullptr && sup->is_array() && sup->as_array().size() == 3U);
        }
    }

    for (int id : {8, 9, 10, 11, 12}) {
        CHECK(get_error_code(find_msg(by_id, "i:" + std::to_string(id))) == -32602);
    }
}

void test_legacy_versions() {
    const auto tools = sample_tools();
    const glyphometry::mcp::Handler handler = [](std::string_view, const boost::json::object &, std::stop_token) {
        return make_text_result("ok");
    };

    // 2025-11-25 lifecycle + stateless modern coexistence before legacy init
    {
        const auto p_mod = modern_params();
        const auto p_call = tool_call_params("echo", false);
        boost::json::object p_bad_init;
        p_bad_init.emplace("capabilities", "bad");
        boost::json::object p_init;
        p_init.emplace("protocolVersion", "2025-11-25");
        p_init.emplace("capabilities", boost::json::object{});
        p_init.emplace("clientInfo", boost::json::object{{"name", "c"}, {"version", "1"}});

        std::string in_data;
        in_data += req_line(1, "ping");
        in_data += req_line(2, "tools/list");
        in_data += req_line(3, "tools/list", &p_mod);
        in_data += req_line(4, "initialize", &p_bad_init);
        in_data += req_line(5, "initialize", &p_init);
        in_data += req_line(6, "tools/list");
        in_data += notif_line("notifications/initialized");
        in_data += req_line(7, "tools/list");
        in_data += req_line(8, "tools/call", &p_call);
        in_data += req_line(9, "initialize", &p_init);

        std::istringstream in(in_data);
        std::ostringstream out;
        CHECK(glyphometry::mcp::serve(in, out, tools, handler) == 0);
        const auto msgs = parse_output_lines(out.str());
        CHECK(msgs.size() == 9U);
        const auto by_id = index_by_id(msgs);

        const auto *r1 = as_result_obj(find_msg(by_id, "i:1"));
        CHECK(r1 != nullptr && r1->empty());
        CHECK(get_error_code(find_msg(by_id, "i:2")) == -32600);
        const auto *r3 = as_result_obj(find_msg(by_id, "i:3"));
        CHECK(r3 != nullptr && is_str_eq(r3->if_contains("resultType"), "complete"));
        CHECK(get_error_code(find_msg(by_id, "i:4")) == -32602);
        const auto *r5 = as_result_obj(find_msg(by_id, "i:5"));
        CHECK(r5 != nullptr && is_str_eq(r5->if_contains("protocolVersion"), "2025-11-25"));
        CHECK(r5 != nullptr && !r5->contains("resultType"));
        CHECK(r5 != nullptr && r5->if_contains("serverInfo") != nullptr &&
              is_str_eq(r5->at("serverInfo").as_object().if_contains("name"), "glyphometry") &&
              is_str_eq(r5->at("serverInfo").as_object().if_contains("version"), GLYPHOMETRY_VERSION_STRING));
        CHECK(get_error_code(find_msg(by_id, "i:6")) == -32600);
        const auto *r7 = as_result_obj(find_msg(by_id, "i:7"));
        CHECK(r7 != nullptr && !r7->contains("resultType"));
        const auto *r8 = as_result_obj(find_msg(by_id, "i:8"));
        CHECK(r8 != nullptr && !r8->contains("resultType") && is_str_eq(first_text(r8), "ok"));
        CHECK(get_error_code(find_msg(by_id, "i:9")) == -32600);
    }

    // 2025-06-18 negotiated
    {
        boost::json::object p_init;
        p_init.emplace("protocolVersion", "2025-06-18");
        p_init.emplace("capabilities", boost::json::object{});
        const auto p_call = tool_call_params("echo", false);
        std::string in_data = req_line(1, "initialize", &p_init) +
                              notif_line("notifications/initialized") +
                              req_line(2, "tools/call", &p_call);
        std::istringstream in(in_data);
        std::ostringstream out;
        CHECK(glyphometry::mcp::serve(in, out, tools, handler) == 0);
        const auto by_id = index_by_id(parse_output_lines(out.str()));
        const auto *r1 = as_result_obj(find_msg(by_id, "i:1"));
        CHECK(r1 != nullptr && is_str_eq(r1->if_contains("protocolVersion"), "2025-06-18"));
        CHECK(is_str_eq(first_text(as_result_obj(find_msg(by_id, "i:2"))), "ok"));
    }

    // Unsupported legacy version falls back to 2025-11-25
    {
        boost::json::object p_init;
        p_init.emplace("protocolVersion", "2024-11-05");
        p_init.emplace("capabilities", boost::json::object{});
        std::istringstream in(req_line(1, "initialize", &p_init));
        std::ostringstream out;
        CHECK(glyphometry::mcp::serve(in, out, tools, handler) == 0);
        const auto by_id = index_by_id(parse_output_lines(out.str()));
        const auto *r1 = as_result_obj(find_msg(by_id, "i:1"));
        CHECK(r1 != nullptr && is_str_eq(r1->if_contains("protocolVersion"), "2025-11-25"));
    }
}

void test_tool_errors_and_exceptions() {
    const auto tools = sample_tools();
    const glyphometry::mcp::Handler handler = [](std::string_view name, const boost::json::object &, std::stop_token) -> boost::json::object {
        if (name == "fail_arg") {
            throw std::invalid_argument("bad radius");
        }
        if (name == "fail_run") {
            throw std::runtime_error("solver diverged");
        }
        if (name == "fail_logic") {
            throw std::logic_error("internal bug");
        }
        return make_text_result("recovered");
    };

    const auto p_unk = tool_call_params("nonexistent", true);
    boost::json::object p_bad_args = tool_call_params("echo", true);
    p_bad_args.emplace("arguments", 42);
    const auto p_arg = tool_call_params("fail_arg", true);
    const auto p_run = tool_call_params("fail_run", true);
    const auto p_logic = tool_call_params("fail_logic", true);
    const auto p_ok = tool_call_params("echo", true);

    std::string in_data;
    in_data += req_line(1, "tools/call", &p_unk);
    in_data += req_line(2, "tools/call", &p_bad_args);
    in_data += req_line(3, "tools/call", &p_arg);
    in_data += req_line(4, "tools/call", &p_run);
    in_data += req_line(5, "tools/call", &p_logic);
    in_data += req_line(6, "tools/call", &p_ok);

    std::istringstream in(in_data);
    std::ostringstream out;
    CHECK(glyphometry::mcp::serve(in, out, tools, handler) == 0);
    const auto by_id = index_by_id(parse_output_lines(out.str()));
    CHECK(by_id.size() == 6U);

    CHECK(get_error_code(find_msg(by_id, "i:1")) == -32602);
    CHECK(get_error_code(find_msg(by_id, "i:2")) == -32602);
    const auto *r3 = as_result_obj(find_msg(by_id, "i:3"));
    CHECK(r3 != nullptr && is_bool_eq(r3->if_contains("isError"), true) &&
          is_str_eq(r3->if_contains("resultType"), "complete") && is_str_eq(first_text(r3), "bad radius"));
    const auto *r4 = as_result_obj(find_msg(by_id, "i:4"));
    CHECK(r4 != nullptr && is_bool_eq(r4->if_contains("isError"), true) &&
          is_str_eq(r4->if_contains("resultType"), "complete") && is_str_eq(first_text(r4), "solver diverged"));
    CHECK(get_error_code(find_msg(by_id, "i:5")) == -32603);
    CHECK(is_str_eq(first_text(as_result_obj(find_msg(by_id, "i:6"))), "recovered"));
}

void test_invalid_requests_and_notifications() {
    const auto tools = sample_tools();
    const glyphometry::mcp::Handler handler = [](std::string_view, const boost::json::object &, std::stop_token) {
        return make_text_result("ok");
    };

    std::string in_data;
    in_data += "{not valid json\n";
    in_data += std::string("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\",\"params\":{\"x\":\"") + "\xFF\xFE" + "\"}}\n";
    in_data += "[]\n";
    in_data += "[{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}]\n";
    in_data += "42\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":null,\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":true,\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":1.5,\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":1.0,\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":9007199254740992,\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":-9007199254740992,\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":{},\"method\":\"ping\"}\n";
    in_data += "{}\n";
    in_data += "{\"jsonrpc\":\"1.0\",\"id\":\"bad-ver\",\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":\"unk\",\"method\":\"no/such\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":\"bad-params\",\"method\":\"ping\",\"params\":123}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/unknown\",\"params\":{}}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"method\":\"tools/call\",\"params\":{\"name\":\"echo\"}}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":9007199254740991,\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":-9007199254740991,\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"ping\"}\n";
    in_data += "{\"jsonrpc\":\"2.0\",\"id\":\"\",\"method\":\"ping\"}\n";

    std::istringstream in(in_data);
    std::ostringstream out;
    CHECK(glyphometry::mcp::serve(in, out, tools, handler) == 0);

    const auto msgs = parse_output_lines(out.str());
    CHECK(msgs.size() == 20U);

    int parse_errs = 0;
    int invalid_req_null = 0;
    MsgMap by_id;
    for (const auto &m : msgs) {
        const auto *id = m.if_contains("id");
        CHECK(id != nullptr);
        if (id != nullptr && id->is_null()) {
            const int code = get_error_code(&m);
            if (code == -32700) {
                ++parse_errs;
            } else if (code == -32600) {
                ++invalid_req_null;
            } else {
                CHECK(false);
            }
        } else if (id != nullptr) {
            by_id.emplace(id_key(*id), m);
        }
    }

    CHECK(parse_errs == 2);
    CHECK(invalid_req_null == 11);
    CHECK(get_error_code(find_msg(by_id, "s:bad-ver")) == -32600);
    CHECK(get_error_code(find_msg(by_id, "s:unk")) == -32601);
    CHECK(get_error_code(find_msg(by_id, "s:bad-params")) == -32602);
    CHECK(by_id.contains("i:9007199254740991"));
    CHECK(by_id.contains("i:-9007199254740991"));
    CHECK(by_id.contains("i:0"));
    CHECK(by_id.contains("s:"));
}

void test_bounded_limits_and_recovery() {
    const auto tools = sample_tools();
    const glyphometry::mcp::Handler handler = [](std::string_view, const boost::json::object &, std::stop_token) {
        return make_text_result("ok");
    };

    {
        const std::string deep = std::string(40U, '[') + std::string(40U, ']');
        const std::string oversized(1024U * 1024U + 2048U, 'a');
        std::string in_data = "\n\r\n";
        in_data += "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\",\"params\":{\"d\":" + deep + "}}\n";
        in_data += "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\"}\r\n";
        in_data += oversized + "\n";
        in_data += "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"ping\"}\n";

        std::istringstream in(in_data);
        std::ostringstream out;
        CHECK(glyphometry::mcp::serve(in, out, tools, handler) == 0);
        const auto msgs = parse_output_lines(out.str());
        CHECK(msgs.size() == 4U);
        if (msgs.size() == 4U) {
            CHECK(msgs[0].at("id").is_null() && get_error_code(&msgs[0]) == -32700);
            CHECK(is_int_eq(msgs[1].if_contains("id"), 2) && msgs[1].contains("result"));
            CHECK(msgs[2].at("id").is_null() && get_error_code(&msgs[2]) == -32700);
            CHECK(is_int_eq(msgs[3].if_contains("id"), 3) && msgs[3].contains("result"));
        }
    }

    // Oversized frame terminated by EOF without trailing newline
    {
        std::string oversized(1024U * 1024U + 64U, 'x');
        std::istringstream in(oversized);
        std::ostringstream out;
        CHECK(glyphometry::mcp::serve(in, out, tools, handler) == 0);
        const auto msgs = parse_output_lines(out.str());
        CHECK(msgs.size() == 1U);
        if (msgs.size() == 1U) {
            CHECK(msgs[0].at("id").is_null() && get_error_code(&msgs[0]) == -32700);
        }
    }
}

void test_cancellation_and_pipe_eof() {
    const auto tools = sample_tools();

    std::mutex sync_mtx;
    std::condition_variable sync_cv;
    bool slow_started = false;
    bool slow_finished = false;
    bool slow_observed_stop = false;
    std::atomic<int> never_run_calls{0};

    const glyphometry::mcp::Handler handler = [&](std::string_view name, const boost::json::object &args, std::stop_token st) {
        if (name == "slow") {
            {
                std::lock_guard lock(sync_mtx);
                slow_started = true;
            }
            sync_cv.notify_all();
            std::stop_callback cb(st, [&] {
                {
                    std::lock_guard lock(sync_mtx);
                }
                sync_cv.notify_all();
            });
            std::unique_lock lock(sync_mtx);
            sync_cv.wait(lock, [&] { return st.stop_requested(); });
            slow_observed_stop = st.stop_requested();
            slow_finished = true;
            lock.unlock();
            sync_cv.notify_all();
            return make_text_result("should-be-suppressed");
        }
        if (name == "never_run") {
            never_run_calls.fetch_add(1, std::memory_order_relaxed);
            return make_text_result("should-never-run");
        }
        CHECK(!st.stop_requested());
        return make_text_result(args.empty() ? "echo" : boost::json::serialize(args));
    };

    InPipeBuf in_buf;
    OutPipeBuf out_buf;
    std::istream in(&in_buf);
    std::ostream out(&out_buf);

    int rc = -1;
    std::thread server([&] { rc = glyphometry::mcp::serve(in, out, tools, handler); });

    const auto p_slow = tool_call_params("slow", true);
    const auto p_echo = tool_call_params("echo", true);
    const auto p_never = tool_call_params("never_run", true);
    const auto p_ping = modern_params();

    in_buf.push(req_line(1, "tools/call", &p_slow));
    {
        std::unique_lock lock(sync_mtx);
        sync_cv.wait(lock, [&] { return slow_started; });
    }

    // String id "1" must not collide with integer id 1; id 2 cancelled before start; id 3 drained on EOF.
    in_buf.push(req_line("1", "tools/call", &p_echo));
    in_buf.push(req_line(2, "tools/call", &p_never));
    in_buf.push(req_line(3, "tools/call", &p_echo));

    boost::json::object cancel_2;
    cancel_2.emplace("requestId", 2);
    in_buf.push(notif_line("notifications/cancelled", &cancel_2));
    in_buf.push(req_line(99, "ping", &p_ping));
    out_buf.wait_for_lines(1U);

    boost::json::object cancel_1;
    cancel_1.emplace("requestId", 1);
    in_buf.push(notif_line("notifications/cancelled", &cancel_1));
    in_buf.close();

    server.join();
    CHECK(rc == 0);
    CHECK(slow_observed_stop);
    CHECK(slow_finished);
    CHECK(never_run_calls.load(std::memory_order_relaxed) == 0);

    const auto raw_lines = out_buf.snapshot_lines();
    CHECK(out_buf.flush_count() >= raw_lines.size());

    std::string combined;
    for (const auto &l : raw_lines) {
        combined += l;
        combined.push_back('\n');
    }
    const auto by_id = index_by_id(parse_output_lines(combined));
    CHECK(by_id.size() == 3U);
    CHECK(!by_id.contains("i:1"));
    CHECK(!by_id.contains("i:2"));
    CHECK(by_id.contains("s:1"));
    CHECK(by_id.contains("i:3"));
    CHECK(by_id.contains("i:99"));
    const auto *rs1 = as_result_obj(find_msg(by_id, "s:1"));
    CHECK(rs1 != nullptr && is_str_eq(rs1->if_contains("resultType"), "complete"));
    const auto *ri3 = as_result_obj(find_msg(by_id, "i:3"));
    CHECK(ri3 != nullptr && is_str_eq(ri3->if_contains("resultType"), "complete"));
}

void test_bounded_queue_overflow() {
    const auto tools = sample_tools();

    std::mutex gate_mtx;
    std::condition_variable gate_cv;
    bool gate_entered = false;
    bool gate_open = false;

    const glyphometry::mcp::Handler handler = [&](std::string_view name, const boost::json::object &, std::stop_token) {
        if (name == "gate") {
            {
                std::lock_guard lock(gate_mtx);
                gate_entered = true;
            }
            gate_cv.notify_all();
            std::unique_lock lock(gate_mtx);
            gate_cv.wait(lock, [&] { return gate_open; });
        }
        return make_text_result("done");
    };

    InPipeBuf in_buf;
    OutPipeBuf out_buf;
    std::istream in(&in_buf);
    std::ostream out(&out_buf);

    int rc = -1;
    std::thread server([&] { rc = glyphometry::mcp::serve(in, out, tools, handler); });

    const auto p_gate = tool_call_params("gate", true);
    const auto p_echo = tool_call_params("echo", true);
    in_buf.push(req_line(100, "tools/call", &p_gate));
    {
        std::unique_lock lock(gate_mtx);
        gate_cv.wait(lock, [&] { return gate_entered; });
    }

    constexpr int kFloodCount = 20;
    for (int i = 1; i <= kFloodCount; ++i) {
        in_buf.push(req_line(100 + i, "tools/call", &p_echo));
    }
    in_buf.push(req_line(200, "ping"));
    out_buf.wait_for_lines(5U);

    {
        std::lock_guard lock(gate_mtx);
        gate_open = true;
    }
    gate_cv.notify_all();
    in_buf.close();

    server.join();
    CHECK(rc == 0);

    std::string combined;
    for (const auto &l : out_buf.snapshot_lines()) {
        combined += l;
        combined.push_back('\n');
    }
    const auto by_id = index_by_id(parse_output_lines(combined));
    CHECK(by_id.size() == static_cast<std::size_t>(kFloodCount + 2));
    CHECK(by_id.contains("i:100"));
    CHECK(by_id.contains("i:200"));

    int succeeded = 0;
    int busy = 0;
    for (int i = 1; i <= kFloodCount; ++i) {
        const auto *m = find_msg(by_id, "i:" + std::to_string(100 + i));
        if (m != nullptr && m->contains("result")) {
            ++succeeded;
        } else if (get_error_code(m) == -32000) {
            ++busy;
        } else {
            CHECK(false);
        }
    }
    CHECK(succeeded == 16);
    CHECK(busy == 4);
}

} // namespace

int main() {
    try {
        test_modern_stateless();
        test_legacy_versions();
        test_tool_errors_and_exceptions();
        test_invalid_requests_and_notifications();
        test_bounded_limits_and_recovery();
        test_cancellation_and_pipe_eof();
        test_bounded_queue_overflow();
    } catch (const std::exception &e) {
        std::cerr << "UNHANDLED EXCEPTION: " << e.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "UNHANDLED UNKNOWN EXCEPTION\n";
        return 1;
    }

    const int fails = g_failures.load(std::memory_order_relaxed);
    if (fails != 0) {
        std::cerr << fails << " check(s) failed\n";
        return 1;
    }
    return 0;
}
