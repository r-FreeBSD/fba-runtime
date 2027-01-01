/* Exercise the standard GTK file chooser from inside a disposable FBA. */
#include <gtk/gtk.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int result = 1;

static gboolean
timed_out(gpointer unused)
{
	(void)unused;
	fputs("File chooser did not respond\n", stderr);
	gtk_main_quit();
	return G_SOURCE_REMOVE;
}

static gboolean
replace_document(const char *uri, const char *text)
{
	GError *error = NULL;
	GFile *file = g_file_new_for_uri(uri);
	gboolean ok = g_file_replace_contents(file, text, strlen(text), NULL, FALSE,
	    G_FILE_CREATE_PRIVATE | G_FILE_CREATE_REPLACE_DESTINATION, NULL, NULL, &error);
	if (!ok)
		fprintf(stderr, "Could not write the approved document: %s\n", error->message);
	g_clear_error(&error);
	g_object_unref(file);
	return ok;
}

static gboolean
resize_document(GFile *file)
{
	char *path = g_file_get_path(file);
	int fd = path ? open(path, O_WRONLY) : -1;
	gboolean ok = fd != -1 && ftruncate(fd, 64 * 1024 * 1024 + 1) == -1 && errno == EFBIG;
	if (!ok)
		g_printerr("Opening the document or checking the truncate limit failed\n");
	if (ok && ftruncate(fd, 5) == -1) {
		perror("ftruncate granted file descriptor");
		ok = FALSE;
	}
	if (fd != -1)
		close(fd);
	char *contents = NULL;
	gsize size = 0;
	if (ok && truncate(path, 7) == -1) {
		perror("truncate granted pathname");
		ok = FALSE;
	}
	ok = ok && g_file_load_contents(file, NULL, &contents, &size, NULL, NULL) &&
	    size == 7 && memcmp(contents, "first\0\0", 7) == 0;
	g_free(contents);
	g_free(path);
	return ok;
}

static void
saved(GtkNativeDialog *dialog, gint response, gpointer unused)
{
	(void)unused;
	char *uri = gtk_file_chooser_get_uri(GTK_FILE_CHOOSER(dialog));
	if (response == GTK_RESPONSE_ACCEPT && uri != NULL &&
	    g_str_has_prefix(uri, "file:///.fba-documents/") &&
	    replace_document(uri, "first GTK save\n") &&
	    g_file_set_contents("document-uri", uri, -1, NULL)) {
		puts("gtk-standard-save-file=ok");
		result = 0;
	}
	g_free(uri);
	gtk_main_quit();
}

static void
selected(GtkNativeDialog *dialog, gint response, gpointer unused)
{
	(void)unused;
	if (response == GTK_RESPONSE_ACCEPT) {
		char *name = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
		char *content = NULL;
		const char prefix[] = "/.fba-session/documents/";
		if (name != NULL && strncmp(name, prefix, sizeof(prefix) - 1) == 0 &&
		    g_file_get_contents(name, &content, NULL, NULL) &&
		    strcmp(content, "native FBA portal fixture\n") == 0) {
			puts("gtk-standard-file-chooser=ok");
			if (access("/.fba-documents", R_OK) == 0) {
				GtkFileChooserNative *save = gtk_file_chooser_native_new(
				    "Save a test file", NULL, GTK_FILE_CHOOSER_ACTION_SAVE, NULL, NULL);
				gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(save), "approved-save.txt");
				g_signal_connect(save, "response", G_CALLBACK(saved), NULL);
				gtk_native_dialog_show(GTK_NATIVE_DIALOG(save));
				g_free(content);
				g_free(name);
				return;
			}
			result = 0;
		}
		g_free(content);
		g_free(name);
	}
	gtk_main_quit();
}

static void
edited(GDBusConnection *connection, const gchar *sender, const gchar *object,
    const gchar *interface, const gchar *signal, GVariant *response, gpointer data)
{
	(void)connection; (void)sender; (void)object; (void)interface; (void)signal; (void)data;
	guint code;
	GVariant *values;
	char **uris = NULL;
	g_variant_get(response, "(u@a{sv})", &code, &values);
	if (code == 0 && g_variant_lookup(values, "uris", "^as", &uris) && uris[0] &&
	    g_str_has_prefix(uris[0], "file:///.fba-documents/") &&
	    replace_document(uris[0], "edited through writable open\n")) {
		puts("gtk-writable-open=ok");
		result = 0;
	}
	g_strfreev(uris);
	g_variant_unref(values);
	gtk_main_quit();
}

static int
request_edit(void)
{
	const char *bus = "org.freedesktop.portal.Desktop";
	const char *object = "/org/freedesktop/portal/desktop";
	const char *chooser = "org.freedesktop.portal.FileChooser";
	GDBusConnection *connection = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if (connection == NULL)
		return 1;
	guint subscription = g_dbus_connection_signal_subscribe(connection, bus,
	    "org.freedesktop.portal.Request", "Response", NULL, NULL, G_DBUS_SIGNAL_FLAGS_NONE, edited, NULL, NULL);
	GVariantBuilder options;
	g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&options, "{sv}", "writable", g_variant_new_boolean(TRUE));
	GVariant *reply = g_dbus_connection_call_sync(connection, bus, object, chooser, "OpenFile",
	    g_variant_new("(ssa{sv})", "", "Edit a test file", &options),
	    G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, NULL);
	if (reply != NULL) {
		g_variant_unref(reply);
		g_timeout_add_seconds(60, timed_out, NULL);
		gtk_main();
	}
	g_dbus_connection_signal_unsubscribe(connection, subscription);
	g_object_unref(connection);
	return result;
}

int
main(int argc, char **argv)
{
	if (geteuid() == 0)
		return 1;
	g_setenv("GTK_USE_PORTAL", "1", TRUE);
	g_setenv("GDK_PIXBUF_MODULE_FILE", "/usr/local/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache", TRUE);
	g_setenv("XDG_DATA_DIRS", "/usr/local/share:/usr/share", TRUE);
	g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
	gtk_init(&argc, &argv);
	if (access("expect-service-stop", F_OK) == 0) {
		if (!g_file_set_contents("service-test-ready", "", 0, NULL))
			return 1;
		for (;;)
			pause();
	}
	if (access("choose-edit", F_OK) == 0)
		return request_edit();
	char *uri = NULL;
	if (g_file_get_contents("document-uri", &uri, NULL, NULL)) {
		GFile *file = g_file_new_for_uri(uri);
		GFile *parent = g_file_get_parent(file);
		GFile *unrelated = g_file_get_child(parent, "untouched.txt");
		char *contents = NULL;
		gboolean visible = g_file_load_contents(file, NULL, &contents, NULL, NULL, NULL);
		gboolean revoked = access("expect-no-grant", F_OK) == 0;
		gboolean read_only = access("expect-read-only", F_OK) == 0;
		gboolean ok = revoked ? !visible : visible &&
		    !g_file_query_exists(unrelated, NULL) && strcmp(contents, "first GTK save\n") == 0 &&
		    (read_only ? !replace_document(uri, "unexpected replacement\n") :
		    resize_document(file) && replace_document(uri, "updated from second GTK launch\n"));
		g_free(contents);
		g_object_unref(unrelated);
		g_object_unref(parent);
		g_object_unref(file);
		g_free(uri);
		if (ok)
			puts(revoked ? "gtk-previous-grant=denied" :
			    read_only ? "gtk-read-only-replacement=denied" : "gtk-persistent-writable-document=ok");
		return ok ? 0 : 1;
	}
	GtkFileChooserNative *dialog = gtk_file_chooser_native_new(
	    "Open a test file", NULL, GTK_FILE_CHOOSER_ACTION_OPEN, NULL, NULL);
	g_signal_connect(dialog, "response", G_CALLBACK(selected), NULL);
	g_timeout_add_seconds(60, timed_out, NULL);
	gtk_native_dialog_show(GTK_NATIVE_DIALOG(dialog));
	gtk_main();
	g_object_unref(dialog);
	return result;
}
