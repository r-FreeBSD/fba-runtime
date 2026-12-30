CC?=cc
LOCALBASE?=/usr/local
PREFIX?=/usr/local
VERSION?=0.5.0
CFLAGS?=-O2 -Wall -Wextra -Wpedantic
CPPFLAGS+=-I$(LOCALBASE)/include -DFBA_PREFIX='"$(PREFIX)"'
LDFLAGS+=-L$(LOCALBASE)/lib
LDLIBS+=-lucl -larchive -lcrypto -ljail
PYTHON?=python3

all: fba

fba: src/fba.c src/access.h src/backend.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ src/fba.c $(LDLIBS)

test: fba
	$(PYTHON) tests/test_runtime.py
	$(PYTHON) tests/test_build.py
	$(PYTHON) tests/test_portal.py
	$(PYTHON) tests/test_save_portal.py
	$(PYTHON) tests/test_imagine_fixture.py
	$(PYTHON) tests/test_image_portal.py
	$(PYTHON) tests/test_languages.py
	$(PYTHON) tests/test_install.py
	$(PYTHON) tests/test_action.py

install: fba
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/libexec
	install -m 0555 fba $(DESTDIR)$(PREFIX)/bin/fba
	install -m 0555 fba $(DESTDIR)$(PREFIX)/libexec/fba-run-helper
	install -m 0555 fba $(DESTDIR)$(PREFIX)/libexec/fba-session-child
	install -m 0444 tools/fba-build.py tools/fba-gui.py tools/fba-portal.py tools/fba-image.py $(DESTDIR)$(PREFIX)/libexec/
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
	install -d $(DESTDIR)$(PREFIX)/share/doc/fba-runtime
	install -d $(DESTDIR)$(PREFIX)/share/licenses/fba-runtime
	install -d $(DESTDIR)$(PREFIX)/share/examples/fba-runtime
	install -m 0444 README.md docs/BUNDLES.md docs/NETWORK.md docs/DESKTOP.md docs/SECURITY.md docs/BACKEND.md docs/FIREWALL-VALIDATION.md docs/LANGUAGE-VALIDATION.md docs/GETTING-STARTED.md docs/GITHUB-ACTION.md docs/INSTALL-VALIDATION.md docs/SAVE-AS.md docs/SAVE-AS-VALIDATION.md docs/IMAGE-GENERATION.md docs/IMAGE-GENERATION-VALIDATION.md $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/
	install -d $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/images
	install -m 0444 docs/images/README.md docs/images/hello-world.png docs/images/native-language-demo.png docs/images/save-as-dialog.png $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/images/
	install -d $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/images/imagine-generation
	install -m 0444 docs/images/imagine-generation/*.png docs/images/imagine-generation/README.md $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/images/imagine-generation/
	install -d $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/evidence/image-generation
	install -m 0444 docs/evidence/image-generation/*.json $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/evidence/image-generation/
	install -m 0444 examples/hello-ui/README.md $(DESTDIR)$(PREFIX)/share/doc/fba-runtime/HELLO-UI.md
	install -m 0444 LICENSE $(DESTDIR)$(PREFIX)/share/licenses/fba-runtime/LICENSE
	install -m 0444 packaging/freebsd/doas.conf.sample $(DESTDIR)$(PREFIX)/share/examples/fba-runtime/
	find examples -type d \( -name target -o -name dist -o -name build -o -name .zig-cache \) -prune -o -type f -print | \
	while IFS= read -r source; do \
	  relative=$${source#examples/}; \
	  destination="$(DESTDIR)$(PREFIX)/share/examples/fba-runtime/$$relative"; \
	  install -d "$$(dirname "$$destination")"; \
	  install -m 0444 "$$source" "$$destination"; \
	done

package: fba
	PREFIX="$(PREFIX)" VERSION="$(VERSION)" sh packaging/freebsd/package.sh

clean:
	rm -f fba

.PHONY: all test install package clean
