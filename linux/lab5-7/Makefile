CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Werror -pedantic
LDLIBS ?= -lzmq

.PHONY: all
all: build/manager build/worker

build:
	mkdir -p $@

build/%: src/%.cpp src/messaging.h | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $< $(LDLIBS) -o $@
