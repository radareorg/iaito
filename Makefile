-include config.mk

ifeq ($(shell uname),Darwin)
USER_BUNDLE=$(HOME)/Applications/iaito.app
BIN=build/iaito.app/Contents/MacOS/iaito
else
BIN=build/iaito
endif

QMAKE_FLAGS+=-config release

#install_name_tool -change /path/to/Qt/lib/QtCore.framework/Versions/4.0/QtCore
#        @executable_path/../Frameworks/QtCore.framework/Versions/4.0/QtCore
#       plugandpaint.app/Contents/plugins/libpnp_basictools.dylib

ifeq ($(WANT_PYTHON_BINDINGS),1)
QMAKE_FLAGS+=IAITO_ENABLE_PYTHON_BINDINGS=true
endif
ifeq ($(WANT_DEBUGGER),0)
QMAKE_FLAGS+=IAITO_ENABLE_DEBUGGER=false
else
QMAKE_FLAGS+=IAITO_ENABLE_DEBUGGER=true
endif
ifeq ($(WANT_CRASH_REPORTS),1)
QMAKE_FLAGS+=IAITO_ENABLE_CRASH_REPORTS=true
endif
QMAKE_FLAGS+=PREFIX=$(PREFIX)
INDENT_IMAGE_NAME ?= clang-format-image
INDENT_IMAGE_TAG ?= llvm20
INDENT_IMAGE := $(INDENT_IMAGE_NAME):$(INDENT_IMAGE_TAG)
INDENT_FILES := $(shell find src \( -name '*.cpp' -o -name '*.h' \))
CLANG_FORMAT ?= clang-format-20

all: iaito

CXX?=g++

reset:
	rm -rf ~/.config/radareorg/iaito.conf

QTLIBS=$(shell grep "^LIBS" build/Makefile | cut -d = -f 2-)
R2LIBS=$(shell pkg-config --cflags --libs r_core)
R2_LIBEXT=$(shell r2 -H R2_LIBEXT)
R2_USER_PLUGINS=$(shell r2 -H R2_USER_PLUGINS)

plugin core_plugin: iaito
	SUBLIBS=true $(CXX) $(addprefix build/,$(shell sed -n 's/^IAITO_OBJECTS = //p' build/iaito-objects.pri)) src/CorePlugin.cpp -shared -fPIC $(QTLIBS) $(R2LIBS) -o build/CorePlugin.$(R2_LIBEXT)
	mkdir -p $(R2_USER_PLUGINS)
	rm -f $(R2_USER_PLUGINS)/IaitoPlugin.$(R2_LIBEXT)
	cp -f build/CorePlugin.$(R2_LIBEXT) $(R2_USER_PLUGINS)/IaitoPlugin.$(R2_LIBEXT)

asan:
	$(MAKE) iaito CXXFLAGS="$(CXXFLAGS) -fsanitize=address" \
		CFLAGS="$(CFLAGS) -fsanitize=address" LDFLAGS="$(LDFLAGS) -fsanitize=address"

clean:
	rm -f src/ui_*.h
	rm -f src/moc_*
	rm -rf build

dist:
ifeq ($(shell uname),Darwin)
	$(MAKE) -C dist/macos
else
	$(MAKE) -C dist/debian
endif

mrproper: clean
	git clean -xdf

.PHONY: install run user-install dist macos clean mrproper install-translations
.PHONY: dockindent dockindent-image indent indent-host
.PHONY: install-deeplink uninstall-deeplink

# force qt5 build when QtCreator is installed in user's home
ifeq ($(shell test -x ~/Qt/5.*/clang_64/bin/qmake || echo err),)
QMAKE=~/Qt/5.*/clang_64/bin/qmake
endif

QMAKE ?= qmake
export QMAKE QMAKE_FLAGS CXXFLAGS CFLAGS LDFLAGS

.PHONY: iaito build asan FORCE
iaito: build
	$(MAKE) -C build -f Makefile -f ../scripts/build-deps.mk all iaito-objects

build: build/Makefile

# Compare the effective options, including command-line and environment overrides.
build/.iaito-config: FORCE
	@mkdir -p build
	@printf '%s\n' "$$QMAKE" "$$QMAKE_FLAGS" "$$CXXFLAGS" "$$CFLAGS" "$$LDFLAGS" > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv -f $@.tmp $@; fi

build/Makefile: build/.iaito-config $(wildcard config.mk) src/Iaito.pro
	cd build && $(QMAKE) ../src/Iaito.pro $(QMAKE_FLAGS)

install-man:
	mkdir -p "${DESTDIR}${MANDIR}/man1"
	for FILE in src/*.1 ; do ${INSTALL_MAN} "$$FILE" "${DESTDIR}${MANDIR}/man1" ; done

install: iaito
ifeq ($(shell uname),Darwin)
	sh scripts/install-bundle.sh build/iaito.app "$(DESTDIR)/Applications/iaito.app"
	mkdir -p $(DESTDIR)/$(PREFIX)/bin
	ln -fs  '/Applications/iaito.app/Contents/MacOS/iaito' $(DESTDIR)/$(PREFIX)'/bin/iaito'
else
	$(MAKE) -C build install INSTALL_ROOT=$(DESTDIR)
	# Refresh the desktop DB so the .desktop MimeType registers iaito://
	-update-desktop-database "$(DESTDIR)$(PREFIX)/share/applications" 2>/dev/null
endif
	$(MAKE) install-man

uninstall:
ifeq ($(shell uname),Darwin)
	rm -rf $(DESTDIR)/Applications/iaito.app
	rm -rf "$(DESTDIR)/$(PREFIX)/bin/iaito"
else
	rm -rf "$(DESTDIR)/$(PREFIX)/share/iaito"
	rm -rf "$(DESTDIR)/$(PREFIX)/bin/iaito"
endif
	rm -f "${DESTDIR}$(MANDIR)/man1/iaito.1"
	-$(MAKE) uninstall-deeplink

user-install: iaito
ifeq ($(shell uname),Darwin)
	sh scripts/install-bundle.sh build/iaito.app "$(USER_BUNDLE)"
else
	$(MAKE) -C build install INSTALL_ROOT=/ PREFIX=${HOME}/.local
endif
	$(MAKE) install-man DESTDIR=/ PREFIX="$(HOME)/.local" MANDIR="$(HOME)/.local/share/man"
ifeq ($(shell uname),Darwin)
	sh scripts/deeplink/register.sh "$(USER_BUNDLE)"
else
	$(MAKE) install-deeplink
endif

user-uninstall:
ifeq ($(shell uname),Darwin)
	rm -rf "$(USER_BUNDLE)"
	rm -f "$(HOME)/.local/share/man/man1/iaito.1"
	-$(MAKE) uninstall-deeplink
else
	$(MAKE) uninstall DESTDIR=/ PREFIX=${HOME}/.local MANDIR=${HOME}/.local/share/man
endif

ifneq ($(shell uname),Darwin)
run: install-desktop-user
endif

run:
	rarun2 libpath=$(shell r2 -H R2_LIBDIR) program=$(BIN)

install-desktop-user:
	@mkdir -p $(HOME)/.local/share/applications
	@mkdir -p $(HOME)/.local/share/icons/hicolor/scalable/apps
	@cp -f src/org.radare.iaito.desktop $(HOME)/.local/share/applications/org.radare.iaito.desktop
	@cp -f src/img/org.radare.iaito.svg $(HOME)/.local/share/icons/hicolor/scalable/apps/org.radare.iaito.svg
	@$(MAKE) install-deeplink

# Register/unregister the iaito:// deep link URI scheme handler
install-deeplink:
ifeq ($(shell uname),Darwin)
	sh scripts/deeplink/register.sh "$(DESTDIR)/Applications/iaito.app"
else
	sh scripts/deeplink/register.sh
endif

uninstall-deeplink:
	sh scripts/deeplink/unregister.sh

gdb:
	gdb --args $(BIN)

lldb:
	lldb -- $(BIN)

src/translations/README.md:
	git clone https://github.com/radareorg/iaito-translations.git src/translations

install-translations: src/translations/README.md
	$(MAKE) -C src/translations install PREFIX="$(DESTDIR)/$(PREFIX)"

user-install-translations: src/translations/README.md
	$(MAKE) -C src/translations user-install

dockindent:
	$(MAKE) dockindent-image
	docker run --rm -v "$$PWD:/project" $(INDENT_IMAGE) -i $(INDENT_FILES)

dockindent-image:
	docker image inspect $(INDENT_IMAGE) >/dev/null 2>&1 || \
		$(MAKE) -C scripts/indent IMAGE_NAME=$(INDENT_IMAGE_NAME) IMAGE_TAG=$(INDENT_IMAGE_TAG)

fmt format indent:
	$(MAKE) dockindent

indent-host:
	$(CLANG_FORMAT) --version | grep 'version 20.'
	$(CLANG_FORMAT) -i $(INDENT_FILES)
