CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Werror -pedantic

.PHONY: all
all: build/scheduler build/csv_jobs

build:
	mkdir -p $@

build/scheduler: src/scheduler.cpp src/dag.cpp src/dag.h | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) src/scheduler.cpp src/dag.cpp -o $@

build/csv_jobs: src/csv_jobs.cpp | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $< -o $@
