# Only suites using common.mk link the application objects.
SUITES ?= $(sort $(dir $(shell grep -l '^include ../common.mk' */Makefile)))
SELECTED := $(patsubst %/,%,$(SUITES))

.PHONY: all check iaito $(SELECTED)
all: $(SELECTED)

iaito:
	$(MAKE) -C .. > /dev/null

$(SELECTED): iaito
	$(MAKE) -C $@ IAITO_BUILT=1

# Build in parallel, then run each suite in its own working directory.
check: all
	@set -e; for suite in $(SELECTED); do \
		(cd "$$suite" && QT_QPA_PLATFORM=offscreen "./build/test_$$suite"); \
	done
