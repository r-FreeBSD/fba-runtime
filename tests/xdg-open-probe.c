/* Exercise the standard GTK file chooser from inside a disposable FBA. */
#include <gtk/gtk.h>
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
			result = 0;
		}
		g_free(content);
		g_free(name);
	}
	gtk_main_quit();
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
	GtkFileChooserNative *dialog = gtk_file_chooser_native_new(
	    "Open a test file", NULL, GTK_FILE_CHOOSER_ACTION_OPEN, NULL, NULL);
	g_signal_connect(dialog, "response", G_CALLBACK(selected), NULL);
	g_timeout_add_seconds(60, timed_out, NULL);
	gtk_native_dialog_show(GTK_NATIVE_DIALOG(dialog));
	gtk_main();
	g_object_unref(dialog);
	return result;
}
