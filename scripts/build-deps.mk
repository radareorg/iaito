# qmake tracks source changes but not compiler flags or feature switches.
IAITO_CONFIG ?= .iaito-config
$(OBJECTS) $(filter moc_%.cpp,$(SOURCES)): $(IAITO_CONFIG)
