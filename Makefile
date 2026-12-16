CC       = gcc
CXX      = g++
CPPFLAGS ?=
CFLAGS   ?= -std=c99 -O2 -Wall -Wextra -Wpedantic
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
LDFLAGS  ?=
LDLIBS   ?=

TARGET_TRIPLE := $(shell $(CXX) -dumpmachine)

ifneq ($(findstring mingw,$(TARGET_TRIPLE)),)
TARGET = wmadecrypt.exe
PLATFORM_LDFLAGS = -municode -static -static-libgcc -static-libstdc++
else
TARGET = wmadecrypt
PLATFORM_LDFLAGS =
endif

CORE_OBJ = main.o asf.o key.o cipher.o batch.o \
           crypto/crypto.o crypto/sha1.o crypto/sha256.o crypto/des.o
OBJ = $(CORE_OBJ) cli.o

# optional gtk 3 desktop frontend: make gui
PKG_CONFIG ?= pkg-config
GUI_TARGET = wmadecrypt-gui
GUI_OBJ = gui.o
GUI_CFLAGS = $(shell $(PKG_CONFIG) --cflags gtk+-3.0 2>/dev/null)
GUI_LIBS = $(shell $(PKG_CONFIG) --libs gtk+-3.0 2>/dev/null)

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
DESTDIR ?=

DEP = $(OBJ:.o=.d) $(GUI_OBJ:.o=.d)
ARTIFACTS = wmadecrypt wmadecrypt.exe $(GUI_TARGET) $(OBJ) $(GUI_OBJ) $(DEP)

.DEFAULT_GOAL := all

.PHONY: all gui check clean install install-gui uninstall gui-deps-check

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CXX) $(LDFLAGS) $(PLATFORM_LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

gui: $(GUI_TARGET)

gui-deps-check:
	@$(PKG_CONFIG) --exists gtk+-3.0 || { \
	  echo "gtk 3 development files not found. install them with one of:"; \
	  echo "  debian/ubuntu/mint: sudo apt install libgtk-3-dev pkg-config"; \
	  echo "  fedora/rhel:        sudo dnf install gtk3-devel pkgconf-pkg-config"; \
	  echo "  arch/manjaro:       sudo pacman -S gtk3 pkgconf"; \
	  echo "  opensuse:           sudo zypper install gtk3-devel pkg-config"; \
	  echo "  alpine:             sudo apk add gtk+3.0-dev pkgconf"; \
	  exit 1; }

$(GUI_TARGET): $(CORE_OBJ) $(GUI_OBJ) | gui-deps-check
	$(CXX) $(LDFLAGS) -o $@ $(CORE_OBJ) $(GUI_OBJ) $(GUI_LIBS) $(LDLIBS)

gui.o: gui.c | gui-deps-check
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GUI_CFLAGS) -MMD -MP -c $< -o $@

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

%.o: %.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

ifeq ($(OS),Windows_NT)

check: $(TARGET)
	powershell.exe -NoProfile -NonInteractive -Command "& './$(TARGET)' --self-test"

clean:
	powershell.exe -NoProfile -NonInteractive -Command "try { $(foreach f,$(ARTIFACTS),[System.IO.File]::Delete('$(f)');) } catch { throw }; exit 0"

else

check: $(TARGET)
	./$(TARGET) --self-test

clean:
	rm -f $(ARTIFACTS)

install: $(TARGET)
	install -Dm755 $(TARGET) $(DESTDIR)$(BINDIR)/$(TARGET)

install-gui: $(GUI_TARGET)
	install -Dm755 $(GUI_TARGET) $(DESTDIR)$(BINDIR)/$(GUI_TARGET)
	install -Dm644 data/io.github.wmadecrypt.desktop \
	  $(DESTDIR)$(DATADIR)/applications/io.github.wmadecrypt.desktop

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(TARGET) $(DESTDIR)$(BINDIR)/$(GUI_TARGET) \
	  $(DESTDIR)$(DATADIR)/applications/io.github.wmadecrypt.desktop

endif

-include $(DEP)