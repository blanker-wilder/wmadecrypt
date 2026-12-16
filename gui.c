/* SPDX-License-Identifier: GPL-3.0-or-later
 * see COPYING and README.md.
 */

/* gtk 3 desktop frontend for batch restoration.
 *
 * the window keeps a list of queued .wma files. files can be added one
 * by one, by folder (scanned recursively) or by dragging them in from a
 * file manager. the conversion writes into a new output folder and runs
 * on a worker thread that calls the same recover_file() as the cli.
 *
 * gtk 3 is used on purpose: it is packaged on every current linux
 * distribution, including the oldest ones the cli is tested on.
 */

/* realpath() */
#define _XOPEN_SOURCE 700

#include "batch.h"
#include <errno.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <stdlib.h>
#include <string.h>

#define APP_ID "io.github.wmadecrypt"
#define MAX_DEPTH 256

enum {
    COL_NAME,      /* display name of the output-relative path */
    COL_FOLDER,    /* display name of the source directory */
    COL_STATUS,
    COL_COLOR,
    COL_SOURCE,    /* source path in the filesystem encoding */
    COL_RELATIVE,  /* output-relative path in the filesystem encoding */
    N_COLS
};

typedef struct {
    GtkApplication *gtk_app;
    GtkWidget *window, *view, *count_label;
    GtkWidget *add_files, *add_folder, *remove, *clear;
    GtkWidget *parent_chooser, *name_entry, *keep_tree;
    GtkWidget *convert, *stop, *open_output, *progress;
    GtkWidget *log_view;
    GtkListStore *store;
    GHashTable *sources;   /* queued source paths */
    GHashTable *roots;     /* canonical folders that were added */
    gboolean running, close_after, auto_destination, setting_destination;
    gint cancel;
    char *last_output;
} App;

typedef struct {
    char *source, *destination;
    GtkTreeRowReference *row;  /* touched on the main thread only */
} Item;

typedef struct {
    App *app;
    GPtrArray *items;
    char *output;
    GString *last_error;
    const char *current_source;
    guint done, restored, skipped, failed, truncated;
    gboolean cancelled;
} Job;

/* ---------------------------------------------------------------- */
/* small helpers                                                    */

static gboolean is_wma(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && !g_ascii_strcasecmp(name + n - 4, ".wma");
}

static gboolean lexists(const char *path)
{
    GStatBuf st;
    return g_lstat(path, &st) == 0;
}

static gboolean is_real_directory(const char *path)
{
    return g_file_test(path, G_FILE_TEST_IS_DIR) &&
           !g_file_test(path, G_FILE_TEST_IS_SYMLINK);
}

static char *canonical(const char *path)
{
    char *r = realpath(path, NULL);
    char *copy;

    if (!r)
        return g_canonicalize_filename(path, NULL);

    copy = g_strdup(r);
    free(r);
    return copy;
}

/* compare whole components: /music2 is not inside /music. */
static gboolean within(const char *parent, const char *path)
{
    size_t n = strlen(parent);

    if (n > 1 && parent[n - 1] == G_DIR_SEPARATOR)
        --n;

    return !strncmp(parent, path, n) &&
           (path[n] == '\0' || path[n] == G_DIR_SEPARATOR || n == 1);
}

static void log_append(App *app, const char *text, gboolean is_error)
{
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(app->log_view));
    GtkTextIter end;
    GtkTextMark *mark;

    gtk_text_buffer_get_end_iter(buf, &end);

    if (is_error)
        gtk_text_buffer_insert_with_tags_by_name(buf, &end, text, -1, "error", NULL);
    else
        gtk_text_buffer_insert(buf, &end, text, -1);

    /* "end" has right gravity, so it stays after the inserted text. */
    mark = gtk_text_buffer_get_mark(buf, "end");
    gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(app->log_view), mark, 0, FALSE, 0, 0);
}

static void log_printf(App *app, gboolean is_error, const char *fmt, ...)
    G_GNUC_PRINTF(3, 4);

static void log_printf(App *app, gboolean is_error, const char *fmt, ...)
{
    va_list ap;
    char *text;

    va_start(ap, fmt);
    text = g_strdup_vprintf(fmt, ap);
    va_end(ap);

    log_append(app, text, is_error);
    g_free(text);
}

static void message_box(App *app, GtkMessageType type, const char *primary,
                        const char *secondary)
{
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(app->window),
                                          GTK_DIALOG_MODAL |
                                          GTK_DIALOG_DESTROY_WITH_PARENT,
                                          type, GTK_BUTTONS_OK, "%s", primary);

    if (secondary)
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
                                                 "%s", secondary);

    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

/* ---------------------------------------------------------------- */
/* queue management                                                 */

static void update_controls(App *app)
{
    int n = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(app->store), NULL);
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(app->view));
    gboolean idle = !app->running;
    char *text;

    text = n == 1 ? g_strdup("1 file queued")
                  : g_strdup_printf("%d files queued", n);
    gtk_label_set_text(GTK_LABEL(app->count_label), text);
    g_free(text);

    gtk_widget_set_sensitive(app->add_files, idle);
    gtk_widget_set_sensitive(app->add_folder, idle);
    gtk_widget_set_sensitive(app->remove,
                             idle && gtk_tree_selection_count_selected_rows(sel) > 0);
    gtk_widget_set_sensitive(app->clear, idle && n > 0);
    gtk_widget_set_sensitive(app->parent_chooser, idle);
    gtk_widget_set_sensitive(app->name_entry, idle);
    gtk_widget_set_sensitive(app->keep_tree, idle);
    gtk_widget_set_sensitive(app->convert, idle && n > 0);
    gtk_widget_set_sensitive(app->stop, app->running);
    gtk_widget_set_sensitive(app->open_output, idle && app->last_output);
}

/* suggest "<folder>-restored" next to the first thing added, the same
 * default the cli uses, until the user picks a destination themselves.
 */
static void suggest_destination(App *app, const char *parent, const char *name)
{
    if (!app->auto_destination)
        return;

    app->setting_destination = TRUE;
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(app->parent_chooser), parent);
    gtk_entry_set_text(GTK_ENTRY(app->name_entry), name);
    app->setting_destination = FALSE;
    app->auto_destination = FALSE;
}

static gboolean queue_file(App *app, const char *source, const char *relative)
{
    GtkTreeIter iter;
    char *dir, *name, *folder;

    if (g_hash_table_contains(app->sources, source))
        return FALSE;

    dir = g_path_get_dirname(source);
    name = g_filename_display_name(relative);
    folder = g_filename_display_name(dir);

    gtk_list_store_insert_with_values(app->store, &iter, -1,
                                      COL_NAME, name,
                                      COL_FOLDER, folder,
                                      COL_STATUS, "ready",
                                      COL_COLOR, NULL,
                                      COL_SOURCE, source,
                                      COL_RELATIVE, relative,
                                      -1);

    g_hash_table_add(app->sources, g_strdup(source));

    g_free(dir);
    g_free(name);
    g_free(folder);
    return TRUE;
}

typedef struct { char *source, *relative; } Found;

static void found_free(gpointer p)
{
    Found *f = p;
    g_free(f->source);
    g_free(f->relative);
    g_free(f);
}

static gint found_compare(gconstpointer a, gconstpointer b)
{
    const Found *x = *(Found *const *)a, *y = *(Found *const *)b;
    return strcmp(x->relative, y->relative);
}

/* symbolic links are not followed, matching the cli batch mode. */
static void scan(App *app, const char *dir, const char *relative,
                 GPtrArray *found, unsigned depth)
{
    GError *err = NULL;
    GDir *d;
    const char *entry;

    if (depth > MAX_DEPTH) {
        log_printf(app, TRUE, "directory depth limit: %s\n", dir);
        return;
    }

    d = g_dir_open(dir, 0, &err);

    if (!d) {
        log_printf(app, TRUE, "cannot scan directory: %s\n", err->message);
        g_error_free(err);
        return;
    }

    while ((entry = g_dir_read_name(d))) {
        char *path = g_build_filename(dir, entry, NULL);
        char *rel = g_build_filename(relative, entry, NULL);

        if (g_file_test(path, G_FILE_TEST_IS_SYMLINK)) {
            /* skip */
        } else if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
            scan(app, path, rel, found, depth + 1);
        } else if (g_file_test(path, G_FILE_TEST_IS_REGULAR) && is_wma(entry)) {
            Found *f = g_new(Found, 1);
            f->source = path;
            f->relative = rel;
            g_ptr_array_add(found, f);
            continue;
        }

        g_free(path);
        g_free(rel);
    }

    g_dir_close(d);
}

static void add_folder(App *app, const char *path)
{
    char *root = canonical(path);
    char *base = g_path_get_basename(root);
    char *parent = g_path_get_dirname(root);
    char *display = g_filename_display_name(root);
    char *suggested = g_strconcat(base, "-restored", NULL);
    GPtrArray *found = g_ptr_array_new_with_free_func(found_free);
    guint i, added = 0;

    scan(app, root, base, found, 0);
    g_ptr_array_sort(found, found_compare);

    for (i = 0; i < found->len; ++i) {
        Found *f = g_ptr_array_index(found, i);
        added += queue_file(app, f->source, f->relative);
    }

    g_hash_table_add(app->roots, g_strdup(root));
    suggest_destination(app, parent, suggested);

    if (found->len == 0)
        log_printf(app, TRUE, "no .wma files found in %s\n", display);
    else
        log_printf(app, FALSE, "added %u of %u .wma files from %s\n",
                   added, found->len, display);

    g_ptr_array_free(found, TRUE);
    g_free(root);
    g_free(base);
    g_free(parent);
    g_free(display);
    g_free(suggested);
}

static void add_file(App *app, const char *path)
{
    char *source = canonical(path);
    char *base = g_path_get_basename(source);
    char *parent = g_path_get_dirname(source);

    queue_file(app, source, base);
    suggest_destination(app, parent, "wma-restored");

    g_free(source);
    g_free(base);
    g_free(parent);
}

static void add_path(App *app, const char *path)
{
    if (app->running)
        return;

    if (g_file_test(path, G_FILE_TEST_IS_DIR))
        add_folder(app, path);
    else if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
        add_file(app, path);
    else
        log_printf(app, TRUE, "cannot open input: %s\n", path);

    update_controls(app);
}

/* ---------------------------------------------------------------- */
/* toolbar actions                                                  */

static GSList *choose(App *app, const char *title, GtkFileChooserAction action)
{
    GtkFileChooserNative *dlg;
    GSList *names = NULL;

    dlg = gtk_file_chooser_native_new(title, GTK_WINDOW(app->window), action,
                                      "_Add", "_Cancel");
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dlg), TRUE);
    gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(dlg), TRUE);

    if (action == GTK_FILE_CHOOSER_ACTION_OPEN) {
        GtkFileFilter *wma = gtk_file_filter_new();
        GtkFileFilter *all = gtk_file_filter_new();

        gtk_file_filter_set_name(wma, "Windows Media Audio (*.wma)");
        gtk_file_filter_add_pattern(wma, "*.[wW][mM][aA]");
        gtk_file_filter_set_name(all, "All files");
        gtk_file_filter_add_pattern(all, "*");
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), wma);
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), all);
    }

    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT)
        names = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dlg));

    g_object_unref(dlg);
    return names;
}

static void add_chosen(App *app, GSList *names)
{
    GSList *l;

    for (l = names; l; l = l->next)
        add_path(app, l->data);

    g_slist_free_full(names, g_free);
}

static void on_add_files(GtkButton *b, App *app)
{
    (void)b;
    add_chosen(app, choose(app, "Add WMA files", GTK_FILE_CHOOSER_ACTION_OPEN));
}

static void on_add_folder(GtkButton *b, App *app)
{
    (void)b;
    add_chosen(app, choose(app, "Add folders containing WMA files",
                           GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER));
}

static void on_remove(GtkButton *b, App *app)
{
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(app->view));
    GtkTreeModel *model;
    GList *rows = gtk_tree_selection_get_selected_rows(sel, &model);
    GList *refs = NULL, *l;

    (void)b;

    for (l = rows; l; l = l->next)
        refs = g_list_prepend(refs, gtk_tree_row_reference_new(model, l->data));

    for (l = refs; l; l = l->next) {
        GtkTreePath *path = gtk_tree_row_reference_get_path(l->data);
        GtkTreeIter iter;

        if (path && gtk_tree_model_get_iter(model, &iter, path)) {
            char *source;

            gtk_tree_model_get(model, &iter, COL_SOURCE, &source, -1);
            g_hash_table_remove(app->sources, source);
            g_free(source);
            gtk_list_store_remove(app->store, &iter);
        }

        gtk_tree_path_free(path);
        gtk_tree_row_reference_free(l->data);
    }

    g_list_free(refs);
    g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
    update_controls(app);
}

static void on_clear(GtkButton *b, App *app)
{
    (void)b;
    gtk_list_store_clear(app->store);
    g_hash_table_remove_all(app->sources);
    g_hash_table_remove_all(app->roots);
    update_controls(app);
}

static gboolean on_view_key(GtkWidget *w, GdkEventKey *event, App *app)
{
    (void)w;

    if (event->keyval == GDK_KEY_Delete && !app->running) {
        on_remove(NULL, app);
        return TRUE;
    }

    return FALSE;
}

static void on_selection_changed(GtkTreeSelection *sel, App *app)
{
    (void)sel;
    update_controls(app);
}

static void on_drop(GtkWidget *w, GdkDragContext *ctx, gint x, gint y,
                    GtkSelectionData *data, guint info, guint time, App *app)
{
    char **uris = gtk_selection_data_get_uris(data);
    int i;

    (void)w; (void)x; (void)y; (void)info;

    for (i = 0; uris && uris[i]; ++i) {
        char *path = g_filename_from_uri(uris[i], NULL, NULL);

        if (path)
            add_path(app, path);

        g_free(path);
    }

    gtk_drag_finish(ctx, uris != NULL, FALSE, time);
    g_strfreev(uris);
}

static void on_destination_changed(GtkWidget *w, App *app)
{
    (void)w;

    if (!app->setting_destination)
        app->auto_destination = FALSE;
}

static void on_open_output(GtkButton *b, App *app)
{
    GError *err = NULL;
    char *uri;

    (void)b;

    if (!app->last_output)
        return;

    uri = g_filename_to_uri(app->last_output, NULL, NULL);

    if (uri && !gtk_show_uri_on_window(GTK_WINDOW(app->window), uri,
                                       GDK_CURRENT_TIME, &err)) {
        log_printf(app, TRUE, "cannot open folder: %s\n", err->message);
        g_error_free(err);
    }

    g_free(uri);
}

/* ---------------------------------------------------------------- */
/* conversion worker                                                */

typedef struct {
    App *app;
    GtkTreeRowReference *row;
    char *status, *color;
    guint done, total;
    gboolean scroll;
} RowUpdate;

typedef struct {
    App *app;
    char *text;
    gboolean is_error;
} LogUpdate;

static gboolean apply_row_update(gpointer p)
{
    RowUpdate *u = p;
    GtkTreePath *path = gtk_tree_row_reference_get_path(u->row);
    GtkTreeIter iter;
    char *text;

    if (path && gtk_tree_model_get_iter(GTK_TREE_MODEL(u->app->store), &iter, path)) {
        gtk_list_store_set(u->app->store, &iter,
                           COL_STATUS, u->status, COL_COLOR, u->color, -1);

        if (u->scroll)
            gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(u->app->view), path,
                                         NULL, FALSE, 0, 0);
    }

    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(u->app->progress),
                                  u->total ? (double)u->done / u->total : 0);
    text = g_strdup_printf("%u of %u", u->done, u->total);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(u->app->progress), text);

    g_free(text);
    gtk_tree_path_free(path);
    g_free(u->status);
    g_free(u->color);
    g_free(u);
    return G_SOURCE_REMOVE;
}

static void post_row(Job *job, Item *item, const char *status, const char *color,
                     gboolean scroll)
{
    RowUpdate *u = g_new0(RowUpdate, 1);

    u->scroll = scroll;
    u->app = job->app;
    u->row = item->row;
    u->status = g_strdup(status);
    u->color = g_strdup(color);
    u->done = job->done;
    u->total = job->items->len;
    g_idle_add(apply_row_update, u);
}

static gboolean apply_log_update(gpointer p)
{
    LogUpdate *u = p;

    log_append(u->app, u->text, u->is_error);
    g_free(u->text);
    g_free(u);
    return G_SOURCE_REMOVE;
}

static void post_log(App *app, const char *text, gboolean is_error)
{
    LogUpdate *u = g_new0(LogUpdate, 1);

    u->app = app;
    u->text = g_strdup(text);
    u->is_error = is_error;
    g_idle_add(apply_log_update, u);
}

/* runs on the worker thread, inside recover_file(). */
static void on_core_message(int is_error, const char *message, void *data)
{
    Job *job = data;

    post_log(job->app, message, is_error);

    if (is_error) {
        const char *m = message;
        size_t n = strlen(job->current_source);

        /* "source: reason" reads better as just "reason" in the list. */
        if (!strncmp(m, job->current_source, n) && !strncmp(m + n, ": ", 2))
            m += n + 2;

        g_string_assign(job->last_error, m);

        while (job->last_error->len &&
               job->last_error->str[job->last_error->len - 1] == '\n')
            g_string_truncate(job->last_error, job->last_error->len - 1);
    }
}

static gboolean job_finished(gpointer p);

static gpointer worker(gpointer p)
{
    Job *job = p;
    guint i;
    char *line;

    wmadecrypt_set_message_handler(on_core_message, job);

    line = g_strdup_printf("\noutput: %s\n", job->output);
    post_log(job->app, line, FALSE);
    g_free(line);

    for (i = 0; i < job->items->len; ++i) {
        Item *item = g_ptr_array_index(job->items, i);
        char *dir;

        if (g_atomic_int_get(&job->app->cancel)) {
            job->cancelled = TRUE;
            break;
        }

        job->current_source = item->source;
        g_string_truncate(job->last_error, 0);
        post_row(job, item, "converting…", "#1c71d8", TRUE);

        dir = g_path_get_dirname(item->destination);

        if (g_mkdir_with_parents(dir, 0777) != 0 || !is_real_directory(dir)) {
            char *msg = g_strdup_printf("cannot create or use directory: %s\n", dir);

            post_log(job->app, msg, TRUE);
            g_free(msg);
            ++job->failed;
            ++job->done;
            post_row(job, item, "failed: cannot create output folder", "#c01c28", FALSE);

        } else if (lexists(item->destination)) {
            char *msg = g_strdup_printf("skipped (destination exists): %s\n",
                                        item->destination);

            post_log(job->app, msg, FALSE);
            g_free(msg);
            ++job->skipped;
            ++job->done;
            post_row(job, item, "skipped: output already exists", "#986a44", FALSE);

        } else {
            int truncated = 0;
            enum recovery_result r = recover_file(item->source, item->destination,
                                                  1, &truncated);
            ++job->done;

            if (r == RECOVERY_RESTORED && truncated) {
                ++job->restored;
                ++job->truncated;
                post_row(job, item, "restored (source truncated)", "#c64600", FALSE);
            } else if (r == RECOVERY_RESTORED) {
                ++job->restored;
                post_row(job, item, "restored", "#26a269", FALSE);
            } else if (r == RECOVERY_SKIPPED) {
                ++job->skipped;
                post_row(job, item, "skipped: not drm protected", "#986a44", FALSE);
            } else {
                char *status = g_strdup_printf("failed: %s",
                                               job->last_error->len
                                               ? job->last_error->str
                                               : "unknown error");
                ++job->failed;
                post_row(job, item, status, "#c01c28", FALSE);
                g_free(status);
            }
        }

        g_free(dir);
    }

    wmadecrypt_set_message_handler(NULL, NULL);
    g_idle_add(job_finished, job);
    return NULL;
}

static void item_free(gpointer p)
{
    Item *item = p;

    g_free(item->source);
    g_free(item->destination);
    gtk_tree_row_reference_free(item->row);
    g_free(item);
}

static gboolean job_finished(gpointer p)
{
    Job *job = p;
    App *app = job->app;
    char *summary, *details;
    guint i;

    if (job->cancelled) {
        for (i = job->done; i < job->items->len; ++i) {
            Item *item = g_ptr_array_index(job->items, i);
            GtkTreePath *path = gtk_tree_row_reference_get_path(item->row);
            GtkTreeIter iter;

            if (path && gtk_tree_model_get_iter(GTK_TREE_MODEL(app->store), &iter, path))
                gtk_list_store_set(app->store, &iter, COL_STATUS, "stopped",
                                   COL_COLOR, NULL, -1);

            gtk_tree_path_free(path);
        }
    }

    summary = g_strdup_printf("%u restored (%u truncated), %u skipped, %u failed%s",
                              job->restored, job->truncated, job->skipped,
                              job->failed, job->cancelled ? " — stopped" : "");
    log_printf(app, job->failed != 0, "\nsummary: %s\n", summary);

    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app->progress), summary);

    g_free(app->last_output);
    app->last_output = g_strdup(job->output);
    app->running = FALSE;
    update_controls(app);

    if (app->close_after) {
        gtk_widget_destroy(app->window);
    } else {
        details = g_strdup_printf(
            "%s\n\nOutput folder:\n%s%s", summary, job->output,
            job->failed ? "\n\nSee the details log for the reason of each failure." : "");
        message_box(app, job->failed ? GTK_MESSAGE_WARNING : GTK_MESSAGE_INFO,
                    job->cancelled ? "Conversion stopped" : "Conversion finished",
                    details);
        g_free(details);
    }

    g_ptr_array_free(job->items, TRUE);
    g_string_free(job->last_error, TRUE);
    g_free(job->output);
    g_free(job);
    g_free(summary);
    return G_SOURCE_REMOVE;
}

/* insert " (2)", " (3)", ... before the extension until unique. */
static char *unique_destination(GHashTable *used, const char *path)
{
    char *dot = strrchr(path, '.');
    char *slash = strrchr(path, G_DIR_SEPARATOR);
    size_t stem;
    int n;

    if (!g_hash_table_contains(used, path))
        return g_strdup(path);

    stem = dot && (!slash || dot > slash) ? (size_t)(dot - path) : strlen(path);

    for (n = 2;; ++n) {
        char *candidate = g_strdup_printf("%.*s (%d)%s", (int)stem, path, n,
                                          path + stem);

        if (!g_hash_table_contains(used, candidate))
            return candidate;

        g_free(candidate);
    }
}

static char *validated_output(App *app)
{
    const char *name = gtk_entry_get_text(GTK_ENTRY(app->name_entry));
    char *parent = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(app->parent_chooser));
    char *trimmed = g_strstrip(g_strdup(name));
    char *fsname, *canon_parent, *output = NULL;
    GHashTableIter it;
    gpointer key;

    if (!parent) {
        message_box(app, GTK_MESSAGE_ERROR, "Choose where to save",
                    "Pick a location for the new output folder.");
        goto done;
    }

    if (!*trimmed || !strcmp(trimmed, ".") || !strcmp(trimmed, "..") ||
        strchr(trimmed, '/')) {
        message_box(app, GTK_MESSAGE_ERROR, "Invalid folder name",
                    "Enter a name for the new output folder (without slashes).");
        goto done;
    }

    fsname = g_filename_from_utf8(trimmed, -1, NULL, NULL, NULL);

    if (!fsname) {
        message_box(app, GTK_MESSAGE_ERROR, "Invalid folder name", NULL);
        goto done;
    }

    canon_parent = canonical(parent);
    output = g_build_filename(canon_parent, fsname, NULL);
    g_free(canon_parent);
    g_free(fsname);

    if (lexists(output) && !is_real_directory(output)) {
        message_box(app, GTK_MESSAGE_ERROR, "Output folder is not usable",
                    "Something other than a folder already exists with that name.");
        g_clear_pointer(&output, g_free);
        goto done;
    }

    /* like the cli, keep input and output trees apart. */
    g_hash_table_iter_init(&it, app->roots);

    while (g_hash_table_iter_next(&it, &key, NULL)) {
        if (within(key, output) || within(output, key)) {
            message_box(app, GTK_MESSAGE_ERROR, "Output folder overlaps an input folder",
                        "Choose an output folder outside the folders you added.");
            g_clear_pointer(&output, g_free);
            goto done;
        }
    }

    g_hash_table_iter_init(&it, app->sources);

    while (g_hash_table_iter_next(&it, &key, NULL)) {
        if (within(output, key)) {
            message_box(app, GTK_MESSAGE_ERROR, "Output folder contains input files",
                        "Choose a new, separate output folder.");
            g_clear_pointer(&output, g_free);
            goto done;
        }
    }

done:
    g_free(parent);
    g_free(trimmed);
    return output;
}

static void on_convert(GtkButton *b, App *app)
{
    GtkTreeModel *model = GTK_TREE_MODEL(app->store);
    GtkTreeIter iter;
    gboolean keep_tree;
    GHashTable *used;
    Job *job;
    char *output;

    (void)b;

    if (app->running)
        return;

    output = validated_output(app);

    if (!output)
        return;

    if (g_mkdir_with_parents(output, 0777) != 0 || !is_real_directory(output)) {
        message_box(app, GTK_MESSAGE_ERROR, "Cannot create the output folder",
                    g_strerror(errno));
        g_free(output);
        return;
    }

    keep_tree = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(app->keep_tree));
    used = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    job = g_new0(Job, 1);
    job->app = app;
    job->output = output;
    job->items = g_ptr_array_new_with_free_func(item_free);
    job->last_error = g_string_new(NULL);

    if (gtk_tree_model_get_iter_first(model, &iter)) {
        do {
            Item *item = g_new0(Item, 1);
            GtkTreePath *path = gtk_tree_model_get_path(model, &iter);
            char *relative, *planned, *base;

            gtk_tree_model_get(model, &iter, COL_SOURCE, &item->source,
                               COL_RELATIVE, &relative, -1);

            base = g_path_get_basename(relative);
            planned = g_build_filename(output, keep_tree ? relative : base, NULL);
            item->destination = unique_destination(used, planned);
            item->row = gtk_tree_row_reference_new(model, path);
            g_hash_table_add(used, g_strdup(item->destination));
            g_ptr_array_add(job->items, item);

            gtk_list_store_set(app->store, &iter, COL_STATUS, "queued",
                               COL_COLOR, NULL, -1);

            gtk_tree_path_free(path);
            g_free(relative);
            g_free(planned);
            g_free(base);
        } while (gtk_tree_model_iter_next(model, &iter));
    }

    g_hash_table_destroy(used);

    app->running = TRUE;
    g_atomic_int_set(&app->cancel, 0);
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app->progress), 0);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app->progress), "starting…");
    update_controls(app);

    g_thread_unref(g_thread_new("convert", worker, job));
}

static void on_stop(GtkButton *b, App *app)
{
    (void)b;
    g_atomic_int_set(&app->cancel, 1);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app->progress),
                              "stopping after the current file…");
    gtk_widget_set_sensitive(app->stop, FALSE);
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, App *app)
{
    (void)w; (void)e;

    if (!app->running)
        return FALSE;

    /* the worker still posts updates to this window; close afterwards. */
    app->close_after = TRUE;
    on_stop(NULL, app);
    return TRUE;
}

/* ---------------------------------------------------------------- */
/* window                                                           */

static GtkWidget *button(const char *icon, const char *label, GCallback cb, App *app)
{
    GtkWidget *b = gtk_button_new_with_mnemonic(label);

    if (icon) {
        gtk_button_set_image(GTK_BUTTON(b),
                             gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON));
        gtk_button_set_always_show_image(GTK_BUTTON(b), TRUE);
    }

    g_signal_connect(b, "clicked", cb, app);
    return b;
}

static void add_column(App *app, const char *title, int col, gboolean expand,
                       PangoEllipsizeMode ellipsize, int min_width)
{
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *c;

    g_object_set(r, "ellipsize", ellipsize, NULL);
    c = gtk_tree_view_column_new_with_attributes(title, r, "text", col, NULL);

    if (col == COL_STATUS)
        gtk_tree_view_column_add_attribute(c, r, "foreground", COL_COLOR);

    gtk_tree_view_column_set_resizable(c, TRUE);
    gtk_tree_view_column_set_expand(c, expand);
    gtk_tree_view_column_set_min_width(c, min_width);
    gtk_tree_view_column_set_sort_column_id(c, col);
    gtk_tree_view_append_column(GTK_TREE_VIEW(app->view), c);
}

static GtkWidget *build_list(App *app)
{
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    GtkTreeSelection *sel;

    app->store = gtk_list_store_new(N_COLS, G_TYPE_STRING, G_TYPE_STRING,
                                    G_TYPE_STRING, G_TYPE_STRING,
                                    G_TYPE_STRING, G_TYPE_STRING);
    app->view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(app->store));
    g_object_unref(app->store);

    gtk_tree_view_set_rubber_banding(GTK_TREE_VIEW(app->view), TRUE);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(app->view), COL_NAME);

    add_column(app, "File", COL_NAME, TRUE, PANGO_ELLIPSIZE_MIDDLE, 220);
    add_column(app, "Source folder", COL_FOLDER, TRUE, PANGO_ELLIPSIZE_START, 140);
    add_column(app, "Status", COL_STATUS, FALSE, PANGO_ELLIPSIZE_END, 200);

    sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(app->view));
    gtk_tree_selection_set_mode(sel, GTK_SELECTION_MULTIPLE);
    g_signal_connect(sel, "changed", G_CALLBACK(on_selection_changed), app);
    g_signal_connect(app->view, "key-press-event", G_CALLBACK(on_view_key), app);

    gtk_drag_dest_set(app->view, GTK_DEST_DEFAULT_ALL, NULL, 0, GDK_ACTION_COPY);
    gtk_drag_dest_add_uri_targets(app->view);
    g_signal_connect(app->view, "drag-data-received", G_CALLBACK(on_drop), app);

    gtk_widget_set_tooltip_text(app->view,
                                "Drop .wma files or folders here, or use the buttons above.");

    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), app->view);
    gtk_widget_set_vexpand(scroll, TRUE);
    return scroll;
}

static GtkWidget *build_destination(App *app)
{
    GtkWidget *frame = gtk_frame_new("Output");
    GtkWidget *grid = gtk_grid_new();
    GtkWidget *l1 = gtk_label_new_with_mnemonic("Create in:");
    GtkWidget *l2 = gtk_label_new_with_mnemonic("New folder _name:");

    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 10);

    app->parent_chooser = gtk_file_chooser_button_new(
        "Choose where to create the output folder",
        GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(app->parent_chooser),
                                        g_get_home_dir());
    gtk_widget_set_hexpand(app->parent_chooser, TRUE);
    g_signal_connect(app->parent_chooser, "file-set",
                     G_CALLBACK(on_destination_changed), app);

    app->name_entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(app->name_entry), "wma-restored");
    gtk_widget_set_hexpand(app->name_entry, TRUE);
    g_signal_connect(app->name_entry, "changed",
                     G_CALLBACK(on_destination_changed), app);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l2), app->name_entry);

    app->keep_tree = gtk_check_button_new_with_mnemonic(
        "_Keep the subfolder structure of added folders");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->keep_tree), TRUE);

    gtk_widget_set_halign(l1, GTK_ALIGN_END);
    gtk_widget_set_halign(l2, GTK_ALIGN_END);
    gtk_grid_attach(GTK_GRID(grid), l1, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->parent_chooser, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), l2, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->name_entry, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->keep_tree, 1, 2, 1, 1);

    gtk_container_add(GTK_CONTAINER(frame), grid);
    return frame;
}

static GtkWidget *build_log(App *app)
{
    GtkWidget *expander = gtk_expander_new_with_mnemonic("_Details");
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    GtkTextBuffer *buf;
    GtkTextIter end;

    app->log_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(app->log_view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(app->log_view), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(app->log_view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(app->log_view), 6);

    buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(app->log_view));
    gtk_text_buffer_create_tag(buf, "error", "foreground", "#c01c28", NULL);
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_buffer_create_mark(buf, "end", &end, FALSE);

    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_widget_set_size_request(scroll, -1, 140);
    gtk_container_add(GTK_CONTAINER(scroll), app->log_view);
    gtk_container_add(GTK_CONTAINER(expander), scroll);
    return expander;
}

static void build_window(App *app)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    GtkWidget *tools = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    app->window = gtk_application_window_new(app->gtk_app);
    gtk_window_set_title(GTK_WINDOW(app->window), "wmadecrypt — WMA batch restore");
    gtk_window_set_default_size(GTK_WINDOW(app->window), 820, 600);
    gtk_window_set_icon_name(GTK_WINDOW(app->window), "audio-x-generic");
    g_signal_connect(app->window, "delete-event", G_CALLBACK(on_delete), app);

    gtk_container_set_border_width(GTK_CONTAINER(box), 12);

    app->add_files = button("document-open", "Add _Files…", G_CALLBACK(on_add_files), app);
    app->add_folder = button("folder-open", "Add F_older…", G_CALLBACK(on_add_folder), app);
    app->remove = button("list-remove", "_Remove", G_CALLBACK(on_remove), app);
    app->clear = button("edit-clear-all", "C_lear", G_CALLBACK(on_clear), app);
    app->count_label = gtk_label_new(NULL);
    gtk_widget_set_halign(app->count_label, GTK_ALIGN_END);
    gtk_widget_set_hexpand(app->count_label, TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(app->count_label),
                                "dim-label");

    gtk_box_pack_start(GTK_BOX(tools), app->add_files, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tools), app->add_folder, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tools), app->remove, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tools), app->clear, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tools), app->count_label, TRUE, TRUE, 0);

    app->progress = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(app->progress), TRUE);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app->progress), "idle");
    gtk_widget_set_hexpand(app->progress, TRUE);
    gtk_widget_set_valign(app->progress, GTK_ALIGN_CENTER);

    app->open_output = button("folder", "Open _Output", G_CALLBACK(on_open_output), app);
    app->stop = button("process-stop", "_Stop", G_CALLBACK(on_stop), app);
    app->convert = button("media-playback-start", "_Convert All",
                          G_CALLBACK(on_convert), app);
    gtk_style_context_add_class(gtk_widget_get_style_context(app->convert),
                                "suggested-action");

    gtk_box_pack_start(GTK_BOX(actions), app->progress, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(actions), app->open_output, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), app->stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), app->convert, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(box), tools, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), build_list(app), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), build_destination(app), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), actions, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), build_log(app), FALSE, FALSE, 0);

    gtk_container_add(GTK_CONTAINER(app->window), box);
    update_controls(app);
    gtk_widget_show_all(app->window);

    log_append(app, "add .wma files or folders, choose an output folder, then convert.\n"
                    "originals are never modified; existing outputs are never overwritten.\n",
               FALSE);
}

static void on_activate(GtkApplication *gtk_app, App *app)
{
    (void)gtk_app;

    if (!app->window)
        build_window(app);

    gtk_window_present(GTK_WINDOW(app->window));
}

/* "wmadecrypt-gui a.wma music/" and file-manager "open with". */
static void on_open(GApplication *gapp, GFile **files, gint n, const gchar *hint,
                    App *app)
{
    gint i;

    (void)hint;

    on_activate(GTK_APPLICATION(gapp), app);

    for (i = 0; i < n; ++i) {
        char *path = g_file_get_path(files[i]);

        if (path)
            add_path(app, path);

        g_free(path);
    }
}

int main(int argc, char **argv)
{
    App app = {0};
    int status;

    app.auto_destination = TRUE;
    app.sources = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    app.roots = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    g_set_application_name("wmadecrypt");
    app.gtk_app = gtk_application_new(APP_ID, G_APPLICATION_HANDLES_OPEN);
    g_signal_connect(app.gtk_app, "activate", G_CALLBACK(on_activate), &app);
    g_signal_connect(app.gtk_app, "open", G_CALLBACK(on_open), &app);

    status = g_application_run(G_APPLICATION(app.gtk_app), argc, argv);

    g_object_unref(app.gtk_app);
    g_hash_table_destroy(app.sources);
    g_hash_table_destroy(app.roots);
    g_free(app.last_output);
    return status;
}
