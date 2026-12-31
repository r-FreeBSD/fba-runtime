#define DESKTOP_DIR FBA_PREFIX "/share/applications"

static bool
desktop_paths(const char *appdir, const char *id, char target[PATH_MAX], char link[PATH_MAX])
{
	return snprintf(target, PATH_MAX, "%s/launcher.desktop", appdir) < PATH_MAX &&
	    snprintf(link, PATH_MAX, DESKTOP_DIR "/fba-%s.desktop", id) < PATH_MAX;
}

static bool
remove_launcher(const char *appdir, const char *id)
{
	char target[PATH_MAX], link[PATH_MAX], current[PATH_MAX];
	if (!desktop_paths(appdir, id, target, link))
		return false;
	ssize_t n = readlink(link, current, sizeof(current));
	if (n == -1)
		return errno == ENOENT || errno == EINVAL;
	if ((size_t)n != strlen(target) || memcmp(current, target, (size_t)n) != 0)
		return true;
	return ensure_directory(FBA_PREFIX "/share", 0755) &&
	    ensure_directory(DESKTOP_DIR, 0755) && unlink(link) == 0;
}

static bool
write_launcher(const char *appdir, const Manifest *m)
{
	if (!m->gui)
		return remove_launcher(appdir, m->id);
	char target[PATH_MAX], link[PATH_MAX], temp[PATH_MAX], current[PATH_MAX];
	if (!desktop_paths(appdir, m->id, target, link) ||
	    !ensure_directory(FBA_PREFIX "/share", 0755) ||
	    !ensure_directory(DESKTOP_DIR, 0755) ||
	    snprintf(temp, sizeof(temp), "%s/.launcher-XXXXXX", appdir) >= (int)sizeof(temp))
		return false;
	ssize_t n = readlink(link, current, sizeof(current));
	if (n == -1 ? errno != ENOENT :
	    (size_t)n != strlen(target) || memcmp(current, target, (size_t)n) != 0) {
		fprintf(stderr, "Another desktop entry already uses %s\n", link);
		return false;
	}

	int fd = mkstemp(temp);
	if (fd == -1)
		return false;
	FILE *out = fdopen(fd, "w");
	if (out == NULL) {
		close(fd);
		unlink(temp);
		return false;
	}
	fputs("[Desktop Entry]\nType=Application\nName=", out);
	for (const char *p = m->name; *p; p++) {
		if (*p == '\\')
			fputs("\\\\", out);
		else if (*p == ' ')
			fputs("\\s", out);
		else
			fputc(*p, out);
	}
	fprintf(out, "\nIcon=application-x-executable\nTerminal=false\n"
	    "TryExec=" FBA_PREFIX "/bin/fba\nExec=\"" FBA_PREFIX "/bin/fba\" launch %s\n"
	    "Actions=About;\n\n[Desktop Action About]\nName=About\n"
	    "Exec=\"" FBA_PREFIX "/bin/fba\" about --desktop %s\n", m->id, m->id);
	bool ok = fflush(out) == 0 && fchmod(fd, 0644) == 0;
	if (fclose(out) != 0)
		ok = false;
	if (ok && !interrupted && rename(temp, target) == 0)
		return n >= 0 || symlink(target, link) == 0;
	unlink(temp);
	return false;
}

static int
export_launcher(const char *id)
{
	char appdir[PATH_MAX], root[PATH_MAX];
	Manifest m;
	if (geteuid() != 0)
		return EX_NOPERM;
	int lock = lock_installed_app(id);
	if (lock == -1)
		return EX_TEMPFAIL;
	bool ok = valid_id(id) && snprintf(appdir, PATH_MAX, "%s/%s", FBA_DB, id) < PATH_MAX &&
	    installed_root(appdir, root, &m) && strcmp(id, m.id) == 0 && write_launcher(appdir, &m);
	close(lock);
	if (!ok)
		fprintf(stderr, "Could not export the launcher for this installed app\n");
	return ok ? 0 : EX_UNAVAILABLE;
}
