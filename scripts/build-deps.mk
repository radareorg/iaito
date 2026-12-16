# qmake tracks source changes but not compiler flags or feature switches.
IAITO_CONFIG ?= .iaito-config
$(OBJECTS) $(filter moc_%.cpp,$(SOURCES)): $(IAITO_CONFIG)

# Export qmake's current link inputs. Old objects can survive a source removal.
.PHONY: iaito-objects
iaito-objects:
	@printf '%s\n' 'IAITO_OBJECTS = $(OBJECTS)' \
		'CONFIG += $(if $(filter -DQT_NO_DEBUG,$(DEFINES)),release,debug)' \
		'DEFINES += $(patsubst -D%,%,$(filter -DIAITO_%,$(DEFINES)))' > iaito-objects.pri.tmp
	@if cmp -s iaito-objects.pri.tmp iaito-objects.pri; then \
		rm -f iaito-objects.pri.tmp; else mv -f iaito-objects.pri.tmp iaito-objects.pri; fi
