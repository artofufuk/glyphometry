#include <glyphometry/editor.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr, "editor_test line %d: %s (%s)\n", __LINE__, #test, gm_last_error()); \
    exit(EXIT_FAILURE); \
} } while (0)

static gm_outline_t *triangle(unsigned units, double x) {
    gm_outline_t *o = gm_outline_new(units);
    CHECK(o && gm_outline_move_to(o, x, 0) && gm_outline_line_to(o, x + 10, 0));
    CHECK(gm_outline_line_to(o, x, 10) && gm_outline_close(o));
    return o;
}

static gm_editor_t *document(size_t history) {
    gm_outline_t *a = triangle(1000, 0), *b = triangle(1000, 100);
    const gm_outline_t *masters[] = {a, b};
    gm_editor_t *editor = gm_editor_new(masters, 2, history);
    gm_outline_free(a);
    gm_outline_free(b);
    CHECK(editor && gm_editor_revision(editor) == 1);
    return editor;
}

static void check_triangle(const gm_outline_t *o, double x) {
    double left, right;
    CHECK(o && gm_outline_contour_count(o) == 1 && gm_outline_anchor_count(o, 0) == 3);
    CHECK(gm_outline_bounds(o, &left, NULL, &right, NULL) && left == x && right == x + 10);
}

static void check_state(const gm_editor_t *editor, uint64_t revision, double shift) {
    CHECK(gm_editor_revision(editor) == revision);
    for (size_t i = 0; i < 2; ++i) {
        uint64_t snapshot = 0;
        gm_outline_t *o = gm_editor_copy(editor, i, &snapshot);
        CHECK(snapshot == revision);
        check_triangle(o, 100 * i + shift);
        gm_outline_free(o);
    }
}

static int translate(const gm_host_v1_t *host, const gm_job_v1_t *job) {
    CHECK(host->abi_version == GM_PLUGIN_ABI_V1 && host->struct_size >= sizeof *host);
    CHECK(job->abi_version == GM_PLUGIN_ABI_V1 && job->struct_size >= sizeof *job);
    CHECK(job->master_count == 2 && job->revision && !host->cancelled(job->run));
    if (!job->options || job->options_size != sizeof(double))
        return 0;
    double shift;
    memcpy(&shift, job->options, sizeof shift);
    for (size_t i = 0; i < job->master_count; ++i) {
        gm_outline_t *o = host->transform(job->masters[i], 1, 0, 0, 1, shift, 0);
        CHECK(o && host->stage(job->run, i, o));
        /* A staged drawing must survive mutation and release of its source. */
        gm_anchor_t extra[] = {{.position = {1, 2}, .degree = 1}, {.position = {9, 8}, .degree = 1}};
        CHECK(host->append_anchors(o, extra, 2));
        host->outline_free(o);
    }
    return 1;
}

static const gm_plugin_v1_t move = {
    GM_PLUGIN_ABI_V1, sizeof(gm_plugin_v1_t), "org.example.move", "Move", GM_PLUGIN_EDIT, translate
};

static gm_preview_t *propose(gm_editor_t *editor, double shift) {
    gm_preview_t *p = gm_editor_preview(editor, &move, &shift, sizeof shift, NULL);
    CHECK(p && gm_preview_master_count(p) == 2 && gm_preview_has_edit(p));
    CHECK(gm_preview_revision(p) == gm_editor_revision(editor));
    return p;
}

static void commit(gm_editor_t *editor, double shift) {
    gm_preview_t *p = propose(editor, shift);
    CHECK(gm_editor_commit(editor, p));
    gm_preview_free(p);
}

static void transactions(void) {
    gm_editor_t *editor = document(2), *other = document(0);
    gm_preview_t *p = propose(editor, 4), *stale = propose(editor, 9);
    CHECK(!gm_editor_commit(other, p));
    check_state(other, 1, 0);
    commit(other, 5);
    CHECK(!gm_editor_undo(other, 2));
    check_state(other, 2, 5);
    gm_editor_free(other);

    check_state(editor, 1, 0);
    CHECK(gm_editor_commit(editor, p));
    CHECK(!gm_editor_commit(editor, p) && !gm_editor_commit(editor, stale));
    CHECK(!gm_editor_undo(editor, 1));
    check_state(editor, 2, 4);
    CHECK(gm_editor_undo(editor, 2));
    /* The restored drawing is identical to revision one, but its revision is new. */
    CHECK(!gm_editor_commit(editor, stale) && !gm_editor_redo(editor, 2));
    check_state(editor, 3, 0);
    CHECK(gm_editor_redo(editor, 3));
    check_state(editor, 4, 4);
    commit(editor, 3);
    commit(editor, 2);
    check_state(editor, 6, 9);
    CHECK(gm_editor_undo(editor, 6) && gm_editor_undo(editor, 7));
    CHECK(!gm_editor_undo(editor, 8));
    check_state(editor, 8, 4);
    commit(editor, -6);
    CHECK(!gm_editor_redo(editor, 9));
    check_state(editor, 9, -2);
    gm_editor_free(editor);

    CHECK(gm_preview_revision(p) == 1 && !gm_preview_after(p, 2));
    check_triangle(gm_preview_before(p, 1), 100);
    check_triangle(gm_preview_after(p, 1), 104);
    gm_preview_free(stale);
    gm_preview_free(p);
}

static int inspect(const gm_host_v1_t *host, const gm_job_v1_t *job) {
    char text[] = "vertex";
    char message[1025];
    memset(message, 'x', sizeof message - 1);
    message[sizeof message - 1] = 0;
    const gm_finding_t a = {GM_WARNING, 1, 0, 2, text};
    const gm_finding_t b = {GM_NOTE, SIZE_MAX, SIZE_MAX, SIZE_MAX, message};
    CHECK(host->report(job->run, &a));
    memset(text, 'x', sizeof text - 1);
    CHECK(host->report(job->run, &b));
    message[0] = 0;
    return 1;
}

static void inspection(void) {
    gm_editor_t *editor = document(1);
    gm_plugin_v1_t plugin = move;
    plugin.run = inspect;
    plugin.flags = 0;
    gm_preview_t *p = gm_editor_preview(editor, &plugin, NULL, 0, NULL);
    CHECK(p && !gm_preview_has_edit(p) && !gm_editor_commit(editor, p));
    check_state(editor, 1, 0);
    gm_editor_free(editor);
    CHECK(gm_preview_before(p, 1) == gm_preview_after(p, 1));
    CHECK(gm_preview_finding_count(p) == 2 && !gm_preview_finding(p, 2));
    const gm_finding_t *a = gm_preview_finding(p, 0), *b = gm_preview_finding(p, 1);
    CHECK(a && a->severity == GM_WARNING && a->master == 1 && a->contour == 0 && a->segment == 2);
    CHECK(!strcmp(a->text, "vertex") && b && b->master == SIZE_MAX && strlen(b->text) == 1024);
    gm_preview_free(p);
}

enum fault { PARTIAL, DUPLICATE, FOREIGN_UNITS, OPEN, TOPOLOGY, READ_ONLY, BAD_INDEX, BAD_REPORT,
             CANCEL, RUN_FAILURE, INVALID_RETURN };

struct attempt {
    enum fault fault;
    const gm_finding_t *report;
    gm_cancel_t *token;
};

/* Deliberately ignore rejected submissions. A plugin cannot turn a failed
 * callback into a successful preview by returning 1 or clearing last_error. */
static int faulty(const gm_host_v1_t *host, const gm_job_v1_t *job) {
    const struct attempt *attempt = job->options;
    CHECK(attempt && job->options_size == sizeof *attempt);
    const enum fault fault = attempt->fault;
    host->stage(job->run, 0, job->masters[0]);
    if (fault == PARTIAL)
        return 1;
    gm_outline_t *second = triangle(fault == FOREIGN_UNITS ? 2048 : 1000, 115);
    if (fault == OPEN)
        CHECK(gm_outline_move_to(second, 0, 0));
    if (fault == TOPOLOGY)
        CHECK(gm_outline_move_to(second, 0, 0) && gm_outline_line_to(second, 1, 1) && gm_outline_close(second));
    host->stage(job->run, 1, second);
    host->outline_free(second);
    if (fault == DUPLICATE)
        CHECK(!host->stage(job->run, 1, job->masters[1]));
    if (fault == BAD_INDEX)
        CHECK(!host->stage(job->run, job->master_count, job->masters[0]));
    if (fault == BAD_REPORT)
        CHECK(!host->report(job->run, attempt->report));
    if (fault == CANCEL) {
        gm_cancel_request(attempt->token);
        CHECK(host->cancelled(job->run));
    }
    gm_outline_t *tmp = host->outline_new(1000);
    CHECK(tmp);
    host->outline_free(tmp);
    return fault == RUN_FAILURE ? 0 : fault == INVALID_RETURN ? 2 : 1;
}

static void rollback(void) {
    gm_editor_t *editor = document(2);
    commit(editor, 7);
    CHECK(gm_editor_undo(editor, 2));
    gm_plugin_v1_t plugin = move;
    plugin.run = faulty;
    gm_cancel_t *token = gm_cancel_new();
    CHECK(token);
    for (enum fault f = PARTIAL; f <= INVALID_RETURN; ++f) {
        struct attempt attempt = {f, NULL, token};
        plugin.flags = f == READ_ONLY ? 0 : GM_PLUGIN_EDIT;
        CHECK(!gm_editor_preview(editor, &plugin, &attempt, sizeof attempt, f == CANCEL ? token : NULL));
        CHECK(*gm_last_error());
        check_state(editor, 3, 0);
    }
    double shift = 2;
    CHECK(!gm_editor_preview(editor, &move, &shift, sizeof shift, token));
    gm_cancel_free(token);
    char too_long[1026];
    memset(too_long, 'x', sizeof too_long - 1);
    too_long[sizeof too_long - 1] = 0;
    const gm_finding_t invalid[] = {
        {GM_NOTE, 2, 0, 0, "master"}, {GM_NOTE, 1, 1, 0, "contour"}, {GM_NOTE, 1, 0, 3, "segment"},
        {GM_NOTE, SIZE_MAX, 0, 0, "orphan"}, {GM_NOTE, 0, SIZE_MAX, 0, "orphan"},
        {GM_ERROR + 1, 0, 0, 0, "severity"}, {GM_NOTE, 0, 0, 0, NULL}, {GM_NOTE, 0, 0, 0, too_long}
    };
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        const struct attempt attempt = {BAD_REPORT, &invalid[i], NULL};
        CHECK(!gm_editor_preview(editor, &plugin, &attempt, sizeof attempt, NULL));
    }
    CHECK(gm_editor_redo(editor, 3));
    check_state(editor, 4, 7);
    gm_editor_free(editor);
}

static void validation(void) {
    gm_outline_t *a = triangle(1000, 0), *b = triangle(2000, 0);
    const gm_outline_t *masters[] = {a, b};
    CHECK(!gm_editor_new(masters, 0, 1) && !gm_editor_new(masters, 2, 1));
    CHECK(!gm_editor_new(masters, 1, 65) && !gm_editor_new(NULL, 1, 0));
    CHECK(gm_outline_move_to(a, 0, 0) && !gm_editor_new(masters, 1, 1));
    gm_outline_free(a);
    gm_outline_free(b);

    gm_editor_t *editor = document(1);
    gm_plugin_v1_t bad[] = {move, move, move, move, move, move};
    bad[0].abi_version++;
    bad[1].struct_size--;
    bad[2].flags |= UINT32_C(2);
    bad[3].run = NULL;
    bad[4].identifier = NULL;
    bad[5].name = "";
    double shift = 4;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i)
        CHECK(!gm_editor_preview(editor, &bad[i], &shift, sizeof shift, NULL));
    CHECK(!gm_editor_preview(editor, &move, NULL, sizeof shift, NULL));
    CHECK(!gm_editor_preview(editor, &move, &shift, sizeof shift - 1, NULL));
    struct { gm_plugin_v1_t v1; uint64_t extension; } future = {move, 0};
    future.v1.struct_size = sizeof future;
    gm_preview_t *p = gm_editor_preview(editor, &future.v1, &shift, sizeof shift, NULL);
    CHECK(p && gm_preview_has_edit(p));
    gm_preview_free(p);
    check_state(editor, 1, 0);
    gm_editor_free(editor);
}

int main(void) {
    validation();
    inspection();
    transactions();
    rollback();
    return 0;
}
