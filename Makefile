.PHONY: all ui clean install uninstall debug help detect-distro install-deps check-deps
.DELETE_ON_ERROR:
VERSION := $(shell cat VERSION)
PLUGIN_VERSION ?= $(VERSION)

# Auto-detect: skip sudo when running as root (e.g. sudo make install)
ifeq ($(shell id -u),0)
    SUDO ?=
else
    SUDO ?= sudo
endif
REALOS ?= yes

# Compiler
CC ?= gcc

# External dependencies (pkg-config, cached)
PKG_DEPS = cairo fontconfig gdk-pixbuf-2.0 jansson libcurl libusb-1.0 hidapi-hidraw
PKG_CFLAGS := $(shell pkg-config --cflags $(PKG_DEPS))
PKG_LIBS := $(shell pkg-config --libs $(PKG_DEPS))

# User-overridable flags
CFLAGS ?= -Wall -Wextra -O2
CPPFLAGS ?=
LDFLAGS ?=

# Required project flags (always applied)
override CFLAGS += -std=c99 -pthread
override CPPFLAGS += $(PKG_CFLAGS)
override CPPFLAGS += -DCOOLERDASH_VERSION='"$(VERSION)"'
LDLIBS = $(PKG_LIBS) -lm -pthread

ifeq ($(DEBUG),1)
override CPPFLAGS += -DDEBUG
override CFLAGS += -g -fsanitize=address
override LDFLAGS += -fsanitize=address
endif

TARGET = coolerdash

# Directories
SRCDIR = src
OBJDIR = build
BINDIR = bin
PROGRAM = $(BINDIR)/$(TARGET)

# Keep main separate so renderer tests can link the same production modules.
MAIN_OBJECT = $(OBJDIR)/main.o
SRC_MODULES = $(addprefix $(SRCDIR)/, \
    cli.c daemon_config.c daemon_process.c \
    device/config.c device/config_sensors.c device/config_storage.c device/config_style.c \
    device/profile.c device/images.c device/lcd.c \
    device/hwreport.c device/hwreport_devices.c device/hwreport_io.c device/hwreport_lcd.c \
    device/hwreport_output.c device/hwreport_redact.c device/hwreport_system.c \
    srv/cc_main.c srv/cc_conf.c srv/cc_device_api.c srv/cc_discovery.c srv/cc_http.c \
    srv/cc_sensor.c srv/cc_sensor_slots.c srv/device_info.c \
    srv/plugin_api.c srv/plugin_http.c srv/update.c \
    mods/background.c mods/bar.c mods/circle.c mods/circle_render.c mods/circle_text.c \
    mods/custom.c mods/display.c mods/dual.c mods/elements.c mods/layout.c \
    mods/preview.c mods/readings.c mods/render.c mods/ring.c mods/rings.c \
    mods/shutdown.c mods/shutdown_test.c mods/split.c mods/stream.c mods/text.c mods/tty.c \
    mods/widget_media.c)
OBJECTS = $(patsubst $(SRCDIR)/%.c,$(OBJDIR)/%.o,$(SRC_MODULES)) $(OBJDIR)/presets.o

UI_DIR = etc/coolercontrol/plugins/coolerdash/ui
UI_FILE = $(OBJDIR)/index.html
UI_DIRS = $(addprefix $(UI_DIR)/, panels styles scripts scripts/layout)
UI_SOURCES = $(UI_DIR)/index.html $(UI_DIR)/../config.json \
    $(foreach dir,$(UI_DIRS),$(wildcard $(dir)/*.html $(dir)/*.css $(dir)/*.js))

MANIFEST = etc/coolercontrol/plugins/coolerdash/manifest.toml
PRESETS = etc/coolercontrol/plugins/coolerdash/presets.json
README = README.md

# GNU standard install directories
prefix ?= /usr
exec_prefix ?= $(prefix)
bindir ?= $(exec_prefix)/bin
libexecdir ?= $(exec_prefix)/libexec
INSTALLED_PROGRAM = $(libexecdir)/coolerdash/coolerdash
sysconfdir ?= /etc
datarootdir ?= $(prefix)/share
datadir ?= $(datarootdir)
licensedir ?= $(datarootdir)/licenses/coolerdash

# Install commands
INSTALL ?= install
INSTALL_PROGRAM ?= $(INSTALL)
INSTALL_DATA ?= $(INSTALL) -m 644

# Plugin directory (canonical path per CoolerControl cc-plugins spec)
PLUGINDIR = /var/lib/coolercontrol/plugins/coolerdash
PLUGIN_FILES_TOOL = $(OBJDIR)/plugin-files
COOLERCONTROL_SERVICE ?= coolercontrold

# Colors for terminal output
RED = \033[0;31m
GREEN = \033[0;32m
YELLOW = \033[0;33m
BLUE = \033[0;34m
PURPLE = \033[0;35m
CYAN = \033[0;36m
WHITE = \033[1;37m
RESET = \033[0m

# Default target (GNU convention)
all: $(PROGRAM) $(UI_FILE)

ui: $(UI_FILE)

$(UI_FILE): packaging/assemble-ui.sh $(UI_SOURCES) $(UI_DIRS) | $(OBJDIR)
	@sh packaging/assemble-ui.sh "$(UI_DIR)" > "$@"

$(MAIN_OBJECT): VERSION

$(PROGRAM): $(MAIN_OBJECT) $(OBJECTS) | $(BINDIR)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)
	@printf "$(GREEN)Build successful: $@$(RESET)\n"

$(PLUGIN_FILES_TOOL): packaging/plugin-files.c | $(OBJDIR)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

# Create build directory
$(OBJDIR):
	@mkdir -p $(OBJDIR)

# Create bin directory
$(BINDIR):
	@mkdir -p $(BINDIR)

$(OBJDIR)/presets.c: $(PRESETS) | $(OBJDIR)
	@{ printf 'const char layout_presets_json[] =\n'; \
		sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' "$<" && \
		printf ';\n'; } > "$@"

$(OBJDIR)/presets.o: $(OBJDIR)/presets.c
	@$(CC) $(CPPFLAGS) $(CFLAGS) -c "$<" -o "$@"

# Compile object files from src/ and subdirectories
$(OBJDIR)/%.o: $(SRCDIR)/%.c | $(OBJDIR)
	@mkdir -p $(dir $@)
	@printf "$(YELLOW)Compiling module: $<$(RESET)\n"
	@$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(MAIN_OBJECT:.o=.d) $(OBJECTS:.o=.d)

# Clean Target
clean:
	@printf "$(YELLOW)Cleaning up...$(RESET)\n"
	rm -rf -- "$(OBJDIR)" "$(BINDIR)"
	@printf "$(GREEN)Cleanup completed$(RESET)\n"

# Detect Linux distro via release files, os-release as fallback
detect-distro:
	@if [ -f /etc/arch-release ]; then \
		echo "arch"; \
	elif [ -f /etc/gentoo-release ]; then \
		echo "gentoo"; \
	elif [ -f /etc/debian_version ]; then \
		echo "debian"; \
	elif [ -f /etc/fedora-release ]; then \
		echo "fedora"; \
	elif grep -Eqi '^ID="?(ubuntu|debian)"?$$' /etc/os-release 2>/dev/null; then \
		echo "debian"; \
	elif grep -qi 'opensuse\|suse' /etc/os-release 2>/dev/null; then \
		echo "opensuse"; \
	elif [ -f /etc/redhat-release ]; then \
		echo "rhel"; \
	else \
		echo "unknown"; \
	fi

# Install build/runtime deps per distro
install-deps:
	@DISTRO=$$($(MAKE) --no-print-directory detect-distro); \
	case $$DISTRO in \
		arch) \
            printf "$(GREEN)Installing dependencies for Arch Linux/Manjaro...$(RESET)\n"; \
			$(SUDO) pacman -S --needed cairo curl fontconfig gcc gdk-pixbuf2 hidapi libusb make pkg-config ttf-roboto jansson || { \
                printf "$(RED)Error installing dependencies!$(RESET)\n"; \
				printf "$(YELLOW)Please run manually:$(RESET) $(SUDO) pacman -S cairo curl fontconfig gcc gdk-pixbuf2 hidapi libusb make pkg-config ttf-roboto jansson\n"; \
                exit 1; \
            }; \
            ;; \
        gentoo) \
            printf "$(GREEN)Installing dependencies for Gentoo...$(RESET)\n"; \
            $(SUDO) emerge --noreplace --oneshot sys-devel/gcc dev-build/make virtual/pkgconfig x11-libs/cairo media-libs/fontconfig 'x11-libs/gdk-pixbuf[gif,jpeg,tiff]' net-misc/curl dev-libs/hidapi dev-libs/libusb dev-libs/jansson media-fonts/roboto || { \
                printf "$(RED)Error installing dependencies!$(RESET)\n"; \
                printf "$(YELLOW)Please run manually:$(RESET) $(SUDO) emerge --noreplace --oneshot sys-devel/gcc dev-build/make virtual/pkgconfig x11-libs/cairo media-libs/fontconfig 'x11-libs/gdk-pixbuf[gif,jpeg,tiff]' net-misc/curl dev-libs/hidapi dev-libs/libusb dev-libs/jansson media-fonts/roboto\n"; \
                exit 1; \
            }; \
            ;; \
        debian) \
            printf "$(GREEN)Installing dependencies for Ubuntu/Debian...$(RESET)\n"; \
            $(SUDO) apt update && $(SUDO) apt install -y libcairo2-dev libcurl4-openssl-dev libfontconfig1-dev libgdk-pixbuf-2.0-dev libhidapi-dev libusb-1.0-0-dev gcc make pkg-config fonts-roboto libjansson-dev || { \
                printf "$(RED)Error installing dependencies!$(RESET)\n"; \
                printf "$(YELLOW)Please run manually:$(RESET) $(SUDO) apt install libcairo2-dev libcurl4-openssl-dev libfontconfig1-dev libgdk-pixbuf-2.0-dev libhidapi-dev libusb-1.0-0-dev gcc make pkg-config fonts-roboto libjansson-dev\n"; \
                exit 1; \
            }; \
            ;; \
        fedora) \
            printf "$(GREEN)Installing dependencies for Fedora...$(RESET)\n"; \
            $(SUDO) dnf install -y cairo-devel fontconfig-devel libcurl-devel gdk-pixbuf2-devel hidapi-devel libusb1-devel gcc make pkg-config google-roboto-fonts jansson-devel || { \
                printf "$(RED)Error installing dependencies!$(RESET)\n"; \
                printf "$(YELLOW)Please run manually:$(RESET) $(SUDO) dnf install cairo-devel fontconfig-devel libcurl-devel gdk-pixbuf2-devel hidapi-devel libusb1-devel gcc make pkg-config google-roboto-fonts jansson-devel\n"; \
                exit 1; \
            }; \
            ;; \
        rhel) \
            printf "$(GREEN)Installing dependencies for RHEL/CentOS...$(RESET)\n"; \
            $(SUDO) yum install -y cairo-devel fontconfig-devel libcurl-devel gdk-pixbuf2-devel hidapi-devel libusb1-devel gcc make pkg-config google-roboto-fonts jansson-devel || { \
                printf "$(RED)Error installing dependencies!$(RESET)\n"; \
                printf "$(YELLOW)Please run manually:$(RESET) $(SUDO) yum install cairo-devel fontconfig-devel libcurl-devel gdk-pixbuf2-devel hidapi-devel libusb1-devel gcc make pkg-config google-roboto-fonts jansson-devel\n"; \
                exit 1; \
            }; \
            ;; \
        opensuse) \
            printf "$(GREEN)Installing dependencies for openSUSE...$(RESET)\n"; \
            $(SUDO) zypper install -y cairo-devel fontconfig-devel libcurl-devel gdk-pixbuf-devel 'pkgconfig(hidapi-hidraw)' 'pkgconfig(libusb-1.0)' gcc make pkg-config google-roboto-fonts libjansson-devel || { \
                printf "$(RED)Error installing dependencies!$(RESET)\n"; \
                printf "$(YELLOW)Please run manually:$(RESET) $(SUDO) zypper install cairo-devel fontconfig-devel libcurl-devel gdk-pixbuf-devel 'pkgconfig(hidapi-hidraw)' 'pkgconfig(libusb-1.0)' gcc make pkg-config google-roboto-fonts libjansson-devel\n"; \
                exit 1; \
            }; \
            ;; \
		*) \
			printf "$(RED)Unknown distribution detected!$(RESET)\n"; \
			printf "\n"; \
			printf "$(YELLOW)Please install the following dependencies manually:$(RESET)\n"; \
			printf "\n"; \
			printf "$(WHITE)Arch Linux / Manjaro:$(RESET)\n"; \
			printf "  sudo pacman -S cairo curl fontconfig gcc gdk-pixbuf2 hidapi libusb make pkg-config ttf-roboto jansson\n"; \
			printf "\n"; \
			printf "$(WHITE)Gentoo:$(RESET)\n"; \
			printf "  sudo emerge --noreplace --oneshot sys-devel/gcc dev-build/make virtual/pkgconfig x11-libs/cairo media-libs/fontconfig 'x11-libs/gdk-pixbuf[gif,jpeg,tiff]' net-misc/curl dev-libs/hidapi dev-libs/libusb dev-libs/jansson media-fonts/roboto\n"; \
			printf "\n"; \
			printf "$(WHITE)Ubuntu / Debian:$(RESET)\n"; \
			printf "  sudo apt install libcairo2-dev libcurl4-openssl-dev libfontconfig1-dev libgdk-pixbuf-2.0-dev libhidapi-dev libusb-1.0-0-dev gcc make pkg-config fonts-roboto libjansson-dev\n"; \
			printf "\n"; \
			printf "$(WHITE)Fedora:$(RESET)\n"; \
			printf "  sudo dnf install cairo-devel fontconfig-devel libcurl-devel gdk-pixbuf2-devel hidapi-devel libusb1-devel gcc make pkg-config google-roboto-fonts jansson-devel\n"; \
			printf "\n"; \
			printf "$(WHITE)RHEL / CentOS:$(RESET)\n"; \
			printf "  sudo yum install cairo-devel fontconfig-devel libcurl-devel gdk-pixbuf2-devel hidapi-devel libusb1-devel gcc make pkg-config google-roboto-fonts jansson-devel\n"; \
			printf "\n"; \
			printf "$(WHITE)openSUSE:$(RESET)\n"; \
			printf "  sudo zypper install cairo-devel fontconfig-devel libcurl-devel gdk-pixbuf-devel 'pkgconfig(hidapi-hidraw)' 'pkgconfig(libusb-1.0)' gcc make pkg-config google-roboto-fonts libjansson-devel\n"; \
			printf "\n"; \
			exit 1; \
			;; \
	esac

# Check if required libs are available via pkg-config
check-deps:
	@MISSING=""; \
	for dep in $(PKG_DEPS); do \
		if ! pkg-config --exists $$dep >/dev/null 2>&1; then \
			MISSING="$$MISSING $$dep"; \
		fi; \
	done; \
	if [ -n "$$MISSING" ]; then \
		printf "$(YELLOW)Missing dependencies:$$MISSING$(RESET)\n"; \
		$(MAKE) install-deps; \
	else \
		printf "$(GREEN)All dependencies found$(RESET)\n"; \
	fi

define restart_coolercontrol
@if [ -z "$(DESTDIR)" ] && [ "$(REALOS)" = "yes" ]; then \
		if command -v systemctl >/dev/null 2>&1; then \
			if $(SUDO) systemctl is-active --quiet $(COOLERCONTROL_SERVICE).service; then \
				$(SUDO) systemctl restart $(COOLERCONTROL_SERVICE).service || \
					printf "Note: CoolerControl restart failed.\n" >&2; \
			fi; \
		elif command -v rc-service >/dev/null 2>&1; then \
			for service in $(COOLERCONTROL_SERVICE) coolercontrol; do \
				if $(SUDO) rc-service $$service status >/dev/null 2>&1; then \
					$(SUDO) rc-service $$service restart || \
						printf "Note: CoolerControl restart failed.\n" >&2; \
					break; \
				fi; \
			done; \
		fi; \
	fi
endef

# Install the binary to libexecdir and the plugin data to PLUGINDIR.
install:
	@printf "Installing CoolerDash %s...\n" "$(VERSION)"
	@if [ -z "$(DESTDIR)" ] && [ "$(REALOS)" = "yes" ] && [ "$$(id -u)" -ne 0 ]; then \
		printf "$(RED)Error: Installation requires root privileges$(RESET)\n"; \
		printf "$(YELLOW)Run: sudo make install$(RESET)\n"; \
		exit 1; \
	fi
	@if [ -z "$(DESTDIR)" ] && [ "$(REALOS)" = "yes" ]; then \
		$(MAKE) install-deps; \
	fi
	@$(MAKE) $(PROGRAM) $(PLUGIN_FILES_TOOL) $(UI_FILE)
	@printf "$(CYAN)Installing plugin files...$(RESET)\n"
	@$(INSTALL_PROGRAM) -D $(BINDIR)/$(TARGET) "$(DESTDIR)$(INSTALLED_PROGRAM)"
	@$(INSTALL) -d "$(DESTDIR)$(bindir)"
	@ln -sfnr "$(DESTDIR)$(INSTALLED_PROGRAM)" "$(DESTDIR)$(bindir)/coolerdash"
	@work=$$(mktemp -d /tmp/coolerdash-install.XXXXXXXX) && \
		trap 'rm -rf -- "$$work"' EXIT && \
		$(INSTALL_DATA) "$(README)" "$$work/README.md" && \
		$(INSTALL_DATA) CHANGELOG.md VERSION images/shutdown.png "$$work" && \
		$(INSTALL) -m 600 etc/coolercontrol/plugins/coolerdash/config.json "$$work" && \
		executable="$$(printf '%s' "$(INSTALLED_PROGRAM)" | \
		sed -e 's/[\\"]/\\&/g' -e 's/[\\&|]/\\&/g')" && \
		sed -e 's/{{VERSION}}/$(PLUGIN_VERSION)/g' \
			-e "s|^executable = .*|executable = \"$$executable\"|" \
			"$(MANIFEST)" > "$$work/manifest.toml" && \
		sed 's/{{VERSION}}/$(PLUGIN_VERSION)/g' \
			"$(UI_FILE)" > "$$work/index.html" && \
		"$(PLUGIN_FILES_TOOL)" install "$(DESTDIR)$(PLUGINDIR)" "$$work"
	@printf "  $(GREEN)Binary:$(RESET)       $(DESTDIR)$(INSTALLED_PROGRAM)\n"
	@printf "  $(GREEN)CLI:$(RESET)          $(DESTDIR)$(bindir)/coolerdash\n"
	@printf "  $(GREEN)Config JSON:$(RESET)  $(DESTDIR)$(PLUGINDIR)/config.json\n"
	@printf "  $(GREEN)Web UI:$(RESET)       $(DESTDIR)$(PLUGINDIR)/ui/index.html\n"
	@printf "  $(GREEN)Plugin Lib:$(RESET)   Served by CoolerControl at /plugins/lib/cc-plugin-lib.js\n"
	@printf "  $(GREEN)Plugin:$(RESET)       $(DESTDIR)$(PLUGINDIR)/manifest.toml\n"
	@printf "  $(GREEN)Image:$(RESET)        shutdown.png (coolerdash.png)\n"
	@printf "  $(GREEN)Documentation:$(RESET) README.md, LICENSE, CHANGELOG.md, VERSION\n"
	@printf "\n"
	@printf "$(CYAN)Note: Plugin binary is available at $(INSTALLED_PROGRAM)$(RESET)\\n"
	@printf "\n"
	@printf "$(CYAN)Installing license...$(RESET)\n"
	@$(INSTALL_DATA) -D LICENSE "$(DESTDIR)$(licensedir)/LICENSE"
	@printf "  $(GREEN)License:$(RESET) $(DESTDIR)$(licensedir)/LICENSE\n"
	@printf "\n"
	@printf "$(WHITE)INSTALLATION SUCCESSFUL$(RESET)\n"
	@printf "\n"
	@printf "$(YELLOW)Next steps:$(RESET)\n"
	$(restart_coolercontrol)
	@if command -v systemctl >/dev/null 2>&1; then \
		printf "  $(PURPLE)Restart CoolerControl:$(RESET) systemctl restart $(COOLERCONTROL_SERVICE).service\n"; \
	elif command -v rc-service >/dev/null 2>&1; then \
		printf "  $(PURPLE)Restart CoolerControl:$(RESET) rc-service coolercontrol restart\n"; \
	else \
		printf "  $(PURPLE)Restart CoolerControl:$(RESET) restart your CoolerControl daemon\n"; \
	fi
	@printf "  $(PURPLE)Plugin:$(RESET)         CoolerControl will manage coolerdash automatically\n"
	@printf "\n"

# Uninstall Target
uninstall:
	@printf "\n"
	@printf "$(WHITE)=== COOLERDASH UNINSTALLATION ===$(RESET)\n"
	@printf "\n"
	@if [ -z "$(DESTDIR)" ] && [ "$(REALOS)" = "yes" ] && [ "$$(id -u)" -ne 0 ]; then \
		printf "$(RED)Error: Uninstallation requires root privileges$(RESET)\n"; \
		printf "$(YELLOW)Run: sudo make uninstall$(RESET)\n"; \
		exit 1; \
	fi
	@$(MAKE) $(PLUGIN_FILES_TOOL)
	@"$(PLUGIN_FILES_TOOL)" uninstall "$(DESTDIR)$(PLUGINDIR)"
	@rm -f "$(DESTDIR)$(INSTALLED_PROGRAM)"
	@rmdir "$(DESTDIR)$(libexecdir)/coolerdash" 2>/dev/null || true
	@rm -f "$(DESTDIR)$(bindir)/coolerdash"
	@rm -f "$(DESTDIR)$(licensedir)/LICENSE"
	@rmdir "$(DESTDIR)$(licensedir)" 2>/dev/null || true
	@if [ -d "$(DESTDIR)$(PLUGINDIR)" ]; then \
		printf "$(YELLOW)Runtime data preserved in $(DESTDIR)$(PLUGINDIR)$(RESET)\n"; \
	fi
	$(restart_coolercontrol)
	@printf "\n$(GREEN)Uninstallation completed successfully$(RESET)\n"
	@printf "\n"

# Debug Build
debug:
	@$(MAKE) clean
	@$(MAKE) DEBUG=1 $(PROGRAM)
	@printf "$(GREEN)Debug build created with AddressSanitizer: $(PROGRAM)$(RESET)\n"

# Help
help:
	@printf "\n"
	@printf "$(WHITE)========================================$(RESET)\n"
	@printf "$(WHITE)         COOLERDASH BUILD SYSTEM        $(RESET)\n"
	@printf "$(WHITE)========================================$(RESET)\n"
	@printf "\n"
	@printf "$(YELLOW)Build Targets:$(RESET)\n"
	@printf "  $(GREEN)make$(RESET)              - Compiles the program\n"
	@printf "  $(GREEN)make clean$(RESET)        - Removes compiled files\n"
	@printf "  $(GREEN)make debug$(RESET)        - Debug build with AddressSanitizer\n"
	@printf "\n"
	@printf "$(YELLOW)Installation:$(RESET)\n"
	@printf "  $(GREEN)make install-deps$(RESET)    - Installs required dependencies\n"
	@printf "  $(GREEN)sudo make install$(RESET)    - Installs dependencies, builds + installs\n"
	@printf "  $(GREEN)sudo make uninstall$(RESET) - Uninstalls and preserves user data\n"
	@printf "\n"
	@printf "$(YELLOW)Plugin Management:$(RESET)\n"
	@printf "  $(GREEN)systemctl enable --now $(COOLERCONTROL_SERVICE).service$(RESET)    - Start CoolerControl on systemd\n"
	@printf "  $(GREEN)rc-update add $(COOLERCONTROL_SERVICE) default$(RESET)       - Enable CoolerControl on OpenRC\n"
	@printf "  $(GREEN)rc-service $(COOLERCONTROL_SERVICE) start$(RESET)            - Start CoolerControl on OpenRC\n"
	@printf "  $(BLUE)Note:$(RESET) CoolerControl automatically manages coolerdash lifecycle\n"
	@printf "  $(BLUE)Shutdown:$(RESET) Plugin automatically displays shutdown.png when stopped\n"
	@printf "\n"
	@printf "$(YELLOW)Documentation:$(RESET)\n"
	@printf "  $(GREEN)make help$(RESET)     - Shows this help\n"
	@printf "\n"
	@printf "$(YELLOW)README:$(RESET)\n"
	@printf "  $(GREEN)README.md$(RESET)         - English (main documentation)\n"
	@printf "\n"
	@printf "$(YELLOW)Version Usage:$(RESET)\n"
	@printf "  $(GREEN)Program:$(RESET) $(INSTALLED_PROGRAM) [mode]\n"
	@printf "  $(GREEN)Config:$(RESET)  $(PLUGINDIR)/config.json\n"
	@printf "  $(GREEN)Web UI:$(RESET)  CoolerControl Plugin Settings\n"
	@printf "\n"
