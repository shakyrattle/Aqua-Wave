#-------------------------------------------------------------------------------
# Aqua Wave: a music player for the Nintendo 3DS
#
#   make         Build aqua-wave.3dsx (needs devkitPro, see docs/BUILDING.md)
#   make send    Send the .3dsx to a 3DS waiting in the Homebrew Launcher
#                (press Y there first). Add IP=192.168.x.y if it isn't found.
#   make cia     Build aqua-wave.cia, for the Home Menu (needs makerom and bannertool)
#   make update  Build, then offer the app to a 3DS on the same Wi-Fi until Ctrl+C
#                (there: Settings > Help & about > Update)
#   make release Build both, and gather the files of a GitHub release in release/
#   make test    Build and run the host unit tests (needs only a C compiler)
#   make clean   Remove build output
#
# Only relative paths are used, so the project builds from folders whose names
# contain spaces (devkitPro's template Makefile does not support that).
#-------------------------------------------------------------------------------

TARGET          := aqua-wave
BUILD           := build
SOURCES         := source

# The app's version, as its GitHub release is tagged (v1.0.0): raise it for every release (docs/BUILDING.md).
VERSION         := 1.2.1

APP_TITLE       := Aqua Wave
APP_DESCRIPTION := Music player for the SD card's Music folder
APP_AUTHOR      := Shaky Rattle Team
ICON            := icon.png

# devkitPro locations (override with environment variables if installed elsewhere)
DEVKITPRO       ?= /opt/devkitpro
DEVKITARM       ?= $(DEVKITPRO)/devkitARM
CTRULIB         ?= $(DEVKITPRO)/libctru
PORTLIBS        ?= $(DEVKITPRO)/portlibs/3ds
DKP_TOOLS       ?= $(DEVKITPRO)/tools/bin

CC              := $(DEVKITARM)/bin/arm-none-eabi-gcc
CXX             := $(DEVKITARM)/bin/arm-none-eabi-g++
TOOL_3DSX       := $(DKP_TOOLS)/3dsxtool
TOOL_SMDH       := $(DKP_TOOLS)/smdhtool
TOOL_3DSLINK    := $(DKP_TOOLS)/3dslink
# Only for the Home Menu version (make cia); looked for in tools/bin, then where devkitPro and the shell have them.
find_tool        = $(firstword $(wildcard tools/bin/$(1) $(DKP_TOOLS)/$(1)) $(shell command -v $(1) 2>/dev/null))
TOOL_MAKEROM    := $(call find_tool,makerom)
TOOL_BANNER     := $(call find_tool,bannertool)
HAVE_CIA_TOOLS  := $(and $(TOOL_MAKEROM),$(TOOL_BANNER))

ARCH            := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS          := -g -O2 -fno-math-errno -Wall -Wextra -mword-relocations -ffunction-sections -fdata-sections $(ARCH) -D__3DS__ \
                   -isystem $(CTRULIB)/include -isystem $(PORTLIBS)/include
LDFLAGS         := -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(BUILD)/$(TARGET).map
LIBS            := -L$(CTRULIB)/lib -L$(PORTLIBS)/lib -lcitro2d -lcitro3d -lctru -lm

# Online lyrics need devkitPro's curl (with mbedTLS): sudo dkp-pacman -S 3ds-curl
HAVE_CURL       := $(wildcard $(PORTLIBS)/lib/libcurl.a)
ifneq ($(HAVE_CURL),)
CFLAGS          += -DHAVE_CURL
LIBS            := -L$(CTRULIB)/lib -L$(PORTLIBS)/lib -lcitro2d -lcitro3d -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz -lctru -lm
endif

# Opus songs need devkitPro's libopus: sudo dkp-pacman -S 3ds-libopus
HAVE_OPUS       := $(wildcard $(PORTLIBS)/lib/libopus.a)
ifneq ($(HAVE_OPUS),)
CFLAGS          += -DHAVE_OPUS -isystem $(PORTLIBS)/include/opus
LIBS            := -L$(PORTLIBS)/lib -lopus $(LIBS)
endif

# AAC (.m4a) songs: the decoding half of Fraunhofer's FDK AAC. Without its folder the app builds without them.
FDK             := $(SOURCES)/third_party/fdk-aac
FDK_FILES       := $(wildcard $(FDK)/*/src/*.cpp)
FDK_OBJS        := $(patsubst %.cpp,$(BUILD)/fdk/%.o,$(notdir $(FDK_FILES)))
FDK_INCLUDES    := $(patsubst %,-I%,$(wildcard $(FDK)/*/include))
ifneq ($(FDK_FILES),)
HAVE_AAC        := yes
CFLAGS          += -DHAVE_AAC
$(BUILD)/m4a.o: CFLAGS += $(FDK_INCLUDES:-I%=-isystem %)
endif
vpath %.cpp $(sort $(dir $(FDK_FILES)))

CFILES          := $(wildcard $(SOURCES)/*.c)
# Pictures built into the app (Cute Cat's sprites): assets/name.png becomes name_png and name_png_size.
ASSETS          := $(wildcard assets/*.png)
ASSET_OBJS      := $(ASSETS:assets/%.png=$(BUILD)/%_png.o)
ASSET_HEADERS   := $(ASSETS:assets/%.png=$(BUILD)/%_png.h)
# Cute Cat's font (Cherry Bomb One), made into a 3DS font with only the characters in cute-chars.txt.
CUTE_FONT       := assets/fonts/CherryBombOne-Regular.ttf
# Terminal's font (Bitstream Vera Sans Mono), all of its characters (Latin-1).
MONO_FONT       := assets/fonts/VeraMono.ttf
# Okay Hey's brush font (Permanent Marker): it only writes in capitals, so marker-chars.txt is its characters
# without the lower-case letters (text_upper makes them capitals).
MARKER_FONT     := assets/fonts/PermanentMarker-Regular.ttf
# A plain bold font for themes from the SD card (Droid Sans Bold), the characters in cute-chars.txt.
SANS_FONT        := assets/fonts/DroidSans-Bold.ttf
# The languages in lang/ besides English, which is in the code.
LANGUAGES       := fr es de it ja
OFILES          := $(CFILES:$(SOURCES)/%.c=$(BUILD)/%.o) $(BUILD)/index_html.o $(BUILD)/changelog_md.o $(LANGUAGES:%=$(BUILD)/lang_%_txt.o) $(ASSET_OBJS) $(BUILD)/cute_font_gz.o \
                   $(BUILD)/mono_font_gz.o $(BUILD)/marker_font_gz.o $(BUILD)/sans_font_gz.o \
                   $(FDK_OBJS)
WEB_PAGE        := web/index.html

# Host unit tests: the modules that do not depend on libctru.
HOST_CC         ?= cc
HOST_CXX        ?= c++
TEST_SANITIZE   ?= -fsanitize=address,undefined
TEST_SOURCES    := tests/test_main.c tests/test_media.c tests/test_web.c tests/test_share.c tests/test_search.c tests/test_stats.c tests/test_year.c tests/test_lang.c tests/test_sound.c tests/test_update.c tests/test_vistheme.c $(SOURCES)/formats.c $(SOURCES)/textutil.c \
                   $(SOURCES)/listview.c $(SOURCES)/browser.c $(SOURCES)/player.c \
                   $(SOURCES)/theme.c $(SOURCES)/settings.c $(SOURCES)/tags.c \
                   $(SOURCES)/decoder.c $(SOURCES)/library.c $(SOURCES)/playlist.c \
                   $(SOURCES)/session.c $(SOURCES)/tagwrite.c \
                   $(SOURCES)/webserver.c $(SOURCES)/cover.c $(SOURCES)/zipstream.c $(SOURCES)/lyrics.c $(SOURCES)/lrclib.c $(SOURCES)/spectrum.c \
                   $(SOURCES)/blocks.c $(SOURCES)/vistheme.c $(SOURCES)/share.c $(SOURCES)/search.c $(SOURCES)/stats.c $(SOURCES)/year.c $(SOURCES)/sound.c $(SOURCES)/effects.c $(SOURCES)/update.c $(SOURCES)/changelog.c $(SOURCES)/lang.c $(SOURCES)/covercache.c $(SOURCES)/oggopus.c $(SOURCES)/mp4.c $(SOURCES)/m4a.c
# Third-party decoders: built separately, without warnings (not our code) and without UBSan noise.
TEST_CODECS     := $(SOURCES)/codec_mp3.c $(SOURCES)/codec_flac.c $(SOURCES)/codec_vorbis.c $(SOURCES)/codec_image.c
TEST_CODEC_OBJS := $(TEST_CODECS:$(SOURCES)/%.c=$(BUILD)/host/%.o)
CODEC_SANITIZE  ?= -fsanitize=address
# The computer's own libopus (brew install opus), when it has one, to test Opus songs too.
HOST_OPUS       := $(firstword $(wildcard /opt/homebrew/lib/libopus.a /usr/local/lib/libopus.a))
ifneq ($(HOST_OPUS),)
HOST_CODECS     := -DHAVE_OPUS -isystem $(HOST_OPUS:/lib/libopus.a=/include/opus)
endif
ifneq ($(FDK_FILES),)
HOST_CODECS     += -DHAVE_AAC $(FDK_INCLUDES:-I%=-isystem %)
TEST_CODEC_OBJS += $(patsubst %.cpp,$(BUILD)/host/fdk/%.o,$(notdir $(FDK_FILES)))
endif

.PHONY: FORCE all cia clean release send update test check-toolchain lang
.SECONDARY: # keep the files made on the way (fonts, pictures as source), so nothing is made twice

all: $(TARGET).3dsx

check-toolchain:
	@test -x "$(CC)" || { \
		echo "error: devkitARM was not found at $(DEVKITARM)."; \
		echo "Install devkitPro with the 3ds-dev group (see docs/BUILDING.md), or set DEVKITPRO."; \
		exit 1; }
	@test -f "$(CTRULIB)/include/citro2d.h" || { \
		echo "error: citro2d was not found in $(CTRULIB)."; \
		echo "Install the 3DS libraries with: sudo dkp-pacman -S 3ds-dev"; \
		exit 1; }

$(BUILD):
	@mkdir -p $@

# The vendored decoders are third-party code: compile them without warnings.
$(BUILD)/codec_%.o: CFLAGS += -w

# Which optional libraries are there: installing one compiles everything again.
LIBRARIES       := curl:$(HAVE_CURL) opus:$(HAVE_OPUS) aac:$(HAVE_AAC)
$(BUILD)/libraries.txt: FORCE | $(BUILD)
	@echo "$(LIBRARIES)" | cmp -s - $@ || echo "$(LIBRARIES)" > $@
FORCE:

$(BUILD)/%.o: $(SOURCES)/%.c $(BUILD)/libraries.txt | check-toolchain $(BUILD)
	@echo "  CC    $<"
	@$(CC) -MMD -MP $(CFLAGS) -c $< -o $@

# FDK AAC only knows ARMv6 by other names than the 3DS's (ARMv6K): without these two it uses slow plain C maths.
$(BUILD)/fdk/%.o: %.cpp | check-toolchain $(BUILD)
	@mkdir -p $(BUILD)/fdk
	@echo "  CXX   $<"
	@$(CXX) -MMD -MP $(filter-out -D%,$(CFLAGS)) -w -fno-exceptions -fno-rtti -D__ARM_ARCH_6__ -D__ARM_ARCH_5TE__ \
		$(FDK_INCLUDES) -c $< -o $@

# The computer transfer web page is built into the app (bin2s makes index_html and index_html_size).
$(BUILD)/index_html.s $(BUILD)/index_html.h: $(WEB_PAGE) | check-toolchain $(BUILD)
	@echo "  BIN2S $<"
	@$(DKP_TOOLS)/bin2s -a 4 -H $(BUILD)/index_html.h $< > $(BUILD)/index_html.s

$(BUILD)/index_html.o: $(BUILD)/index_html.s
	@$(CC) -x assembler-with-cpp $(ARCH) -c $< -o $@

$(BUILD)/transfer.o: $(BUILD)/index_html.h
$(BUILD)/transfer.o: CFLAGS += -I$(BUILD)

# What is new in each version, for Settings > Help & about > What's new.
$(BUILD)/changelog_md.s $(BUILD)/changelog_md.h: CHANGELOG.md | check-toolchain $(BUILD)
	@echo "  BIN2S $<"
	@cp $< $(BUILD)/changelog.md
	@$(DKP_TOOLS)/bin2s -a 4 -H $(BUILD)/changelog_md.h $(BUILD)/changelog.md > $(BUILD)/changelog_md.s

$(BUILD)/changelog_md.o: $(BUILD)/changelog_md.s
	@$(CC) -x assembler-with-cpp $(ARCH) -c $< -o $@

$(BUILD)/screens.o: $(BUILD)/changelog_md.h
$(BUILD)/screens.o: CFLAGS += -I$(BUILD)

# The app's text in other languages (lang/README.md).
$(BUILD)/lang_%_txt.s $(BUILD)/lang_%_txt.h: lang/%.txt | check-toolchain $(BUILD)
	@echo "  BIN2S $<"
	@cp $< $(BUILD)/lang_$*.txt
	@$(DKP_TOOLS)/bin2s -a 4 -H $(BUILD)/lang_$*_txt.h $(BUILD)/lang_$*.txt > $(BUILD)/lang_$*_txt.s

$(BUILD)/lang_%_txt.o: $(BUILD)/lang_%_txt.s
	@$(CC) -x assembler-with-cpp $(ARCH) -c $< -o $@

$(BUILD)/app.o: $(LANGUAGES:%=$(BUILD)/lang_%_txt.h)
$(BUILD)/app.o: CFLAGS += -I$(BUILD)

$(BUILD)/%_png.s $(BUILD)/%_png.h: assets/%.png | check-toolchain $(BUILD)
	@echo "  BIN2S $<"
	@$(DKP_TOOLS)/bin2s -a 4 -H $(BUILD)/$*_png.h $< > $(BUILD)/$*_png.s

$(BUILD)/%_png.o: $(BUILD)/%_png.s
	@$(CC) -x assembler-with-cpp $(ARCH) -c $< -o $@

$(BUILD)/cute_font.bcfnt: $(CUTE_FONT) assets/fonts/cute-chars.txt Makefile | check-toolchain $(BUILD)
	@echo "  FONT  $<"
	@$(DKP_TOOLS)/mkbcfnt -s 24 -w assets/fonts/cute-chars.txt -o $@ $< > /dev/null

$(BUILD)/mono_font.bcfnt: $(MONO_FONT) Makefile | check-toolchain $(BUILD)
	@echo "  FONT  $<"
	@$(DKP_TOOLS)/mkbcfnt -s 16 -o $@ $< > /dev/null

$(BUILD)/marker_font.bcfnt: $(MARKER_FONT) assets/fonts/marker-chars.txt Makefile | check-toolchain $(BUILD)
	@echo "  FONT  $<"
	@$(DKP_TOOLS)/mkbcfnt -s 64 -w assets/fonts/marker-chars.txt -o $@ $< > /dev/null

$(BUILD)/sans_font.bcfnt: $(SANS_FONT) assets/fonts/cute-chars.txt Makefile | check-toolchain $(BUILD)
	@echo "  FONT  $<"
	@$(DKP_TOOLS)/mkbcfnt -s 24 -w assets/fonts/cute-chars.txt -o $@ $< > /dev/null

# Fonts are mostly empty space: compressed they take a twentieth of the room, so the app starts sooner (ui.c unpacks one
# the first time it is used).
$(BUILD)/%_font.gz: $(BUILD)/%_font.bcfnt
	@gzip -9n < $< > $@

$(BUILD)/%_font_gz.s $(BUILD)/%_font_gz.h: $(BUILD)/%_font.gz
	@$(DKP_TOOLS)/bin2s -a 4 -H $(BUILD)/$*_font_gz.h $< > $(BUILD)/$*_font_gz.s

$(BUILD)/%_font_gz.o: $(BUILD)/%_font_gz.s
	@$(CC) -x assembler-with-cpp $(ARCH) -c $< -o $@

$(BUILD)/ui.o: $(ASSET_HEADERS) $(BUILD)/cute_font_gz.h $(BUILD)/mono_font_gz.h $(BUILD)/marker_font_gz.h \
                 $(BUILD)/sans_font_gz.h
$(BUILD)/ui.o: CFLAGS += -I$(BUILD)

# Mozilla's certificate authorities, for checking HTTPS servers (only with curl).
ifneq ($(HAVE_CURL),)
OFILES          += $(BUILD)/cacert_pem.o
$(BUILD)/cacert_pem.s $(BUILD)/cacert_pem.h: $(SOURCES)/third_party/cacert.pem | check-toolchain $(BUILD)
	@echo "  BIN2S $<"
	@$(DKP_TOOLS)/bin2s -a 4 -H $(BUILD)/cacert_pem.h $< > $(BUILD)/cacert_pem.s

$(BUILD)/cacert_pem.o: $(BUILD)/cacert_pem.s
	@$(CC) -x assembler-with-cpp $(ARCH) -c $< -o $@

$(BUILD)/net.o: $(BUILD)/cacert_pem.h
$(BUILD)/net.o: CFLAGS += -I$(BUILD)
endif

# When this build was made, for updating (source/updater.c): compiled again whenever anything else changed.
BUILD_INFO      := $(BUILD)/build_info.o
$(BUILD_INFO): $(SOURCES)/build_info.c Makefile $(filter-out $(BUILD_INFO),$(OFILES))
	@id="$$(date '+%Y-%m-%d %H:%M:%S')"; $(CC) $(CFLAGS) -DBUILD_ID="\"$$id\"" -DVERSION="\"$(VERSION)\"" -c $< -o $@ && echo "$$id" > $(BUILD)/build_id.txt

$(BUILD)/$(TARGET).elf: $(OFILES)
	@echo "  LINK  $@"
	@$(CC) $(LDFLAGS) $(OFILES) $(LIBS) -o $@

$(BUILD)/$(TARGET).smdh: $(ICON) Makefile | check-toolchain $(BUILD)
	@echo "  SMDH  $@"
	@$(TOOL_SMDH) --create "$(APP_TITLE)" "$(APP_DESCRIPTION)" "$(APP_AUTHOR)" $(ICON) $@

$(TARGET).3dsx: $(BUILD)/$(TARGET).elf $(BUILD)/$(TARGET).smdh
	@echo "  3DSX  $@"
	@$(TOOL_3DSX) $< $@ --smdh=$(BUILD)/$(TARGET).smdh
	@echo "Built $@"

send: $(TARGET).3dsx
	$(TOOL_3DSLINK) $(if $(IP),-a $(IP)) $(TARGET).3dsx

cia: $(TARGET).cia

$(BUILD)/$(TARGET).bnr: meta/banner.png meta/banner.wav | $(BUILD)
	@echo "  BNR   $@"
	@$(TOOL_BANNER) makebanner -i meta/banner.png -a meta/banner.wav -o $@ > /dev/null

# The Home Menu shows the long name (here just the title), the Homebrew Launcher shows it as a description.
$(BUILD)/$(TARGET)-home.smdh: $(ICON) Makefile | check-toolchain $(BUILD)
	@echo "  SMDH  $@"
	@$(TOOL_SMDH) --create "$(APP_TITLE)" "$(APP_TITLE)" "$(APP_AUTHOR)" $(ICON) $@

# The Home Menu remembers an app's name and icon by its version, even after deleting it: add 1024 whenever the name or the
# icon changes, or the old ones keep showing. (makerom drops part of numbers in between.)
CIA_VERSION     := 1024

ifneq ($(HAVE_CIA_TOOLS),)
$(TARGET).cia: $(BUILD)/$(TARGET).elf $(BUILD)/$(TARGET)-home.smdh $(BUILD)/$(TARGET).bnr meta/aqua-wave.rsf
	@echo "  CIA   $@"
	@$(TOOL_MAKEROM) -f cia -target t -exefslogo -ver $(CIA_VERSION) -o $@ -elf $< -rsf meta/aqua-wave.rsf \
		-icon $(BUILD)/$(TARGET)-home.smdh -banner $(BUILD)/$(TARGET).bnr
	@echo "Built $@"
else
$(TARGET).cia:
	@echo "make cia needs makerom and bannertool in tools/bin (see docs/BUILDING.md)." && false
endif

# The files for a GitHub release, in release/.
release: all cia
	@python3 tools/make_release.py $(VERSION)

# With the tools for it, the Home Menu version is offered too.
update: all $(if $(HAVE_CIA_TOOLS),cia)
	@python3 tools/update_server.py

$(BUILD)/host/codec_%.o: $(SOURCES)/codec_%.c
	@mkdir -p $(BUILD)/host
	$(HOST_CC) -std=gnu11 -g -O1 -w $(CODEC_SANITIZE) -I$(SOURCES) -c $< -o $@

$(BUILD)/host/fdk/%.o: %.cpp
	@mkdir -p $(BUILD)/host/fdk
	@$(HOST_CXX) -g -O1 -w $(CODEC_SANITIZE) -fno-exceptions -fno-rtti $(FDK_INCLUDES) -c $< -o $@

test: $(TEST_CODEC_OBJS) | $(BUILD)
	@mkdir -p $(BUILD)/host
	$(HOST_CC) -std=gnu11 -g -O1 -Wall -Wextra -Werror $(TEST_SANITIZE) $(HOST_CODECS) -I$(SOURCES) \
		$(TEST_SOURCES) $(TEST_CODEC_OBJS) $(HOST_OPUS) -lm -lpthread -o $(BUILD)/host/run_tests
	./$(BUILD)/host/run_tests

# The translations in lang/ against the code.
lang:
	@python3 tools/check_lang.py

clean:
	rm -rf $(BUILD) $(TARGET).3dsx $(TARGET).cia

-include $(OFILES:.o=.d)

