include ../shared/makefiles/Makefile.sources

SOURCES_CXX += $(SRC_DIR)/cdrom/cdrom_drive.cpp
SOURCES_CXX += $(SRC_DIR)/cdrom/cdrom_physical_image.cpp
SOURCES_CXX += $(SRC_DIR)/cdrom/cdrom_drive_linux.cpp
SOURCES_CXX += $(DESKTOP_SRC_DIR)/midi_port_linux.cpp
SOURCES_CXX += $(DESKTOP_SRC_DIR)/serial_device_posix.cpp
SOURCES_CXX += $(DESKTOP_SRC_DIR)/serial_device_linux.cpp

CPPFLAGS += -DGT_ENABLE_PHYSICAL_CDROM
CPPFLAGS += -DGT_ENABLE_MIDI_PORT
ALSA_CFLAGS := $(shell pkg-config --cflags alsa)
ALSA_LIBS := $(shell pkg-config --libs alsa)
CPPFLAGS += $(ALSA_CFLAGS)
LDFLAGS += $(ALSA_LIBS)

include ../shared/makefiles/Makefile.common
