CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Werror -pedantic

.PHONY: all
all: build/librectangles.so build/libtrapezoids.so build/linked build/dynamic

build:
	mkdir -p $@

build/lib%.so: src/%.cpp src/contract.h src/integrate.h | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) -fPIC -shared $< -o $@

build/linked: src/linked.cpp src/commands.cpp src/commands.h src/contract.h build/librectangles.so | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) src/linked.cpp src/commands.cpp -Lbuild -lrectangles -Wl,-rpath,'$$ORIGIN' -o $@

build/dynamic: src/dynamic.cpp src/commands.cpp src/commands.h src/contract.h | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) src/dynamic.cpp src/commands.cpp -ldl -o $@
