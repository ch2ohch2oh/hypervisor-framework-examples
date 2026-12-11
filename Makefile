CXX = clang++
CXXFLAGS ?= -std=c++17 -Wall -Wextra

.PHONY: all run run-echo clean
.DELETE_ON_ERROR:

all: hv-example hv-echo

hv-example: main.cpp
hv-echo: echo.cpp echo_guest.S

hv-example hv-echo: hv_check.h entitlements.plist Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) -o $@ $(filter %.cpp %.S,$^) -framework Hypervisor $(LDLIBS)
	codesign --force --sign - --entitlements entitlements.plist $@

run: hv-example
	./hv-example

run-echo: hv-echo
	./hv-echo

clean:
	rm -f hv-example hv-echo
