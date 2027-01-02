CC?=cc
LOCALBASE?=/usr/local
PREFIX?=/usr/local
VERSION?=0.5.0
CFLAGS?=-O2 -Wall -Wextra -Wpedantic
CPPFLAGS+=-I$(LOCALBASE)/include -DFBA_PREFIX='"$(PREFIX)"'
LDFLAGS+=-L$(LOCALBASE)/lib
LDLIBS+=-lucl -larchive -lcrypto -ljail -lslirp
PYTHON?=python3

all: fba fba-xdg-documents

fba: src/fba.c src/access.h src/user-network.h src/backend.h src/limits.h src/desktop.h src/permissions.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ src/fba.c $(LDLIBS)

fba-xdg-documents: src/xdg-documents.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ src/xdg-documents.c `pkg-config --cflags --libs fuse3`

test: all
	$(PYTHON) tests/test_runtime.py
	$(PYTHON) tests/test_build.py
	$(PYTHON) tests/test_portal.py
	$(PYTHON) tests/test_xdg_portal.py
	$(PYTHON) tests/test_save_portal.py
	$(PYTHON) tests/test_languages.py
	$(PYTHON) tests/test_install.py
	$(PYTHON) tests/test_action.py

install: fba fba-xdg-documents
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/libexec
	install -m 0555 fba $(DESTDIR)$(PREFIX)/bin/fba
	install -m 0555 fba-xdg-documents $(DESTDIR)$(PREFIX)/libexec/fba-xdg-documents
	install -m 0555 fba $(DESTDIR)$(PREFIX)/libexec/fba-run-helper
	install -m 0555 fba $(DESTDIR)$(PREFIX)/libexec/fba-permissions-helper
	install -m 0555 fba $(DESTDIR)$(PREFIX)/libexec/fba-desktop-helper
	install -m 0555 fba $(DESTDIR)$(PREFIX)/libexec/fba-session-child
	install -m 0444 tools/fba-build.py tools/fba-gui.py tools/fba-portal.py tools/fba-xdg-portal.py tools/fba-about.py $(DESTDIR)$(PREFIX)/libexec/
	install -d $(DESTDIR)$(PREFIX)/share/polkit-1/actions
	@set -eu; \
	  target="$(DESTDIR)$(PREFIX)/share/polkit-1/actions/org.r-freebsd.fba.policy"; \
	  rendered=$$(mktemp "$$target.XXXXXX"); \
	  trap 'rm -f "$$rendered"' EXIT; \
	  trap 'exit 1' HUP INT TERM; \
	  sed 's|@PREFIX@|$(PREFIX)|g' packaging/freebsd/org.r-freebsd.fba.policy.in > "$$rendered"; \
	  test ! -d "$$target"; \
	  install -S -m 0444 "$$rendered" "$$target"
	install -d $(DESTDIR)$(PREFIX)/libexec/fba-appjail/bin $(DESTDIR)$(PREFIX)/libexec/fba-appjail/share $(DESTDIR)$(PREFIX)/libexec/fba-appjail/etc/appjail
	ln -sfn $(PREFIX)/bin/appjail $(DESTDIR)$(PREFIX)/libexec/fba-appjail/bin/appjail
	ln -sfn $(PREFIX)/share/appjail $(DESTDIR)$(PREFIX)/libexec/fba-appjail/share/appjail
	@set -eu; \
	  target="$(DESTDIR)$(PREFIX)/libexec/fba-appjail/etc/appjail/appjail.conf"; \
	  rendered=$$(mktemp "$$target.XXXXXX"); \
	  trap 'rm -f "$$rendered"' EXIT; \
	  trap 'exit 1' HUP INT TERM; \
	  sed 's|@PREFIX@|$(PREFIX)|g' packaging/appjail/appjail.conf > "$$rendered"; \
	  test ! -d "$$target"; \
	  install -S -m 0444 "$$rendered" "$$target"
	install -m 0444 packaging/appjail/template.conf $(DESTDIR)$(PREFIX)/libexec/fba-appjail/template.conf
	install -d $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/screenshots
	install -d $(DESTDIR)$(PREFIX)/share/licenses/fba-runtime
	install -d $(DESTDIR)$(PREFIX)/share/examples/fba-runtime
	install -m 0444 README.md docs/BUNDLES.md docs/NETWORK.md docs/DESKTOP.md docs/SECURITY.md docs/BACKEND.md docs/GETTING-STARTED.md docs/GITHUB-ACTION.md docs/SAVE-AS.md $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/
	install -m 0444 examples/hello-ui/README.md $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/HELLO-UI.md
	install -m 0444 docs/screenshots/hello-world-about.png docs/screenshots/hello-world-uninstall.png docs/screenshots/xdg-save-file.png $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/screenshots/
	install -m 0444 docs/screenshots/freebsd-mousepad.png docs/screenshots/freebsd-galculator.png docs/screenshots/freebsd-evince.png $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/screenshots/
	install -m 0444 LICENSE $(DESTDIR)$(PREFIX)/share/licenses/fba-runtime/LICENSE
	install -m 0444 packaging/freebsd/doas.conf.sample $(DESTDIR)$(PREFIX)/share/examples/fba-runtime/
	find examples -type d \( -name target -o -name dist -o -name build -o -name .zig-cache \) -prune -o -type f -print | \
	while IFS= read -r source; do \
	  relative=$${source#examples/}; \
	  destination="$(DESTDIR)$(PREFIX)/share/examples/fba-runtime/$$relative"; \
	  install -d "$$(dirname "$$destination")"; \
	  install -m 0444 "$$source" "$$destination"; \
	done

package: all
	PREFIX="$(PREFIX)" VERSION="$(VERSION)" sh packaging/freebsd/package.sh

clean:
	rm -f fba fba-xdg-documents

.PHONY: all test install package clean
