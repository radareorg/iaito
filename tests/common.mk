include ../../config.mk

SUITE := $(notdir $(CURDIR))
.PHONY: all check
all:
ifndef IAITO_BUILT
	$(MAKE) -C ../.. > /dev/null
endif
	mkdir -p build
	cd build && $(QMAKE) ../$(SUITE).pro
	$(MAKE) -C build -f Makefile -f ../../../scripts/build-deps.mk \
		IAITO_CONFIG=../../../build/.iaito-config all > /dev/null

check: all
	QT_QPA_PLATFORM=offscreen ./build/test_$(SUITE)
