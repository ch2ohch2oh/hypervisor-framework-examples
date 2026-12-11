CXX = clang++
CXXFLAGS ?= -std=c++17 -Wall -Wextra

.PHONY: all run clean
.DELETE_ON_ERROR:

all: hv-example

hv-example: main.cpp entitlements.plist Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) -o $@ $< -framework Hypervisor $(LDLIBS)
	codesign --force --sign - --entitlements entitlements.plist $@

run: hv-example
	./hv-example

clean:
	rm -f hv-example
