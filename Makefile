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

OBJ = main.o asf.o key.o cipher.o batch.o \
      crypto/crypto.o crypto/sha1.o crypto/sha256.o crypto/des.o

DEP = $(OBJ:.o=.d)
ARTIFACTS = wmadecrypt wmadecrypt.exe $(OBJ) $(DEP)

.DEFAULT_GOAL := all

.PHONY: all check clean

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CXX) $(LDFLAGS) $(PLATFORM_LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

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

endif

-include $(DEP)