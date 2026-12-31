# Boron application root makefile

# Since I need to find freestanding C or C++ headers for this platform I can't compile these yet:
NON_ARM_LIBRARIES =
NON_ARM_PROGRAMS =

ifneq ($(TARGET),ARM)
	NON_ARM_LIBRARIES = libC++Support
	NON_ARM_PROGRAMS = Desktop
endif


# Add your libraries applications to this list.
# They will be built in this order - make sure to put libraries and
# applications *after* what they depend on!
APPS := \
	crt0 \
	libboron \
	libflanterm \
	libCoreGraphics \
	$(NON_ARM_LIBRARIES) \
	init \
	test \
	ls \
	cat \
	touch \
	mkdir \
	delete \
	sync \
	mv \
	mklink \
	date \
	VideoTerminal \
	TestHarness \
	MinimalShell \
	MouseTest \
	Hello \
	$(NON_ARM_PROGRAMS)

### Do not modify below ###

.PHONY: all

all:
	@for app in $(APPS); do \
		$(MAKE) -C $$app $(MAKECMDGOALS) || exit $$?; \
	done

# Other goals you might want
clean: all
