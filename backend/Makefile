BARE_HOME ?= ../../bare
override BARE_HOME := $(abspath $(BARE_HOME))
BUILD ?= ../build
override BUILD := $(abspath $(BUILD))
CC ?= cc
PYTHON ?= python3
PKG_CONFIG ?= pkg-config
PROFILE ?= native
GIT_REVISION := $(shell git rev-parse --short=12 HEAD 2>/dev/null)
VERSION ?= $(if $(GIT_REVISION),dev-$(GIT_REVISION),dev-source)
override NETWORK = 1
override TLS = 1
IMAGES ?= 1
CFLAGS ?= -O2 -g
include starter.mk

override CPPFLAGS += -D_GNU_SOURCE -I$(BARE_HOME)/include $(shell $(PKG_CONFIG) --cflags json-c libarchive libcurl sqlite3) -I$(BUILD) -I.
override CFLAGS += -std=c17 -Wall -Wextra -Wpedantic -Werror -pthread
CRYPTO_LIBS ?= $(shell $(PKG_CONFIG) --libs libcrypto)
ifneq ($(filter 1,$(TLS) $(NETWORK)),)
TLS_LIBS ?= $(shell $(PKG_CONFIG) --libs libssl)
endif
ifeq ($(IMAGES),1)
override CPPFLAGS += -DAPP_IMAGES $(shell $(PKG_CONFIG) --cflags libpng)
IMAGE_LIBS ?= $(shell $(PKG_CONFIG) --libs $(if $(filter -static,$(LDFLAGS)),--static) libpng libjpeg)
endif
override LDLIBS += $(shell $(PKG_CONFIG) $(if $(filter -static,$(LDFLAGS)),--static) --libs json-c libarchive) $(IMAGE_LIBS) $(TLS_LIBS) $(CRYPTO_LIBS) -pthread -lm

BARE_LIB_DIR ?= $(BUILD)/libbare
BARE_LIB = $(BARE_LIB_DIR)/libbare.a
# Message formatting uses Bare’s HTML builder even in a build without the PWA.
LIB_PROFILE = native
OBJECTS = $(BUILD)/routes.o $(BUILD)/support.o $(BUILD)/contracts.gen.o $(addprefix $(BUILD)/,db.o auth.o onboarding.o seed.o chat.o workspace.o workspace_db.o members.o storage.o image_preview.o conference.o integrations.o archive.o jobs.o profile.o timezone.o search.o threads.o activity.o bots.o push.o delivery.o links.o resources.o slack.o slash_commands.o live.o)
override CPPFLAGS += -DCHAT_VERSION='"$(VERSION)"' -DAPP_STARTER='"$(STARTER)"'
ifeq ($(DATABASE),1)
override CPPFLAGS += -DAPP_DATABASE
OBJECTS += $(BUILD)/migrations.gen.o
endif
ifeq ($(BROWSER),1)
ifneq ($(PROFILE),api)
LIB_PROFILE = $(PROFILE)
override CPPFLAGS += -DAPP_HTML
OBJECTS += $(BUILD)/assets.gen.o $(BUILD)/chat.assets.o $(BUILD)/panel_views.o $(BUILD)/shell_views.o
ifeq ($(DEV),1)
override CPPFLAGS += -DBARE_DEV -I$(BARE_HOME)/tools/scaffolds/reload
OBJECTS += $(BUILD)/dev.o
endif
endif
endif
ifeq ($(API_AUTH),1)
override CPPFLAGS += -DAPP_API_AUTH
endif

.PHONY: all check test assets FORCE
all: $(BUILD)/supersimplechat $(BUILD)/app

$(BUILD):
	mkdir -p $@

$(BUILD)/configuration: FORCE | $(BUILD)
	@printf '%s\n' '$(CC)' '$(CFLAGS)' '$(CPPFLAGS)' '$(LDLIBS)' '$(LDFLAGS)' '$(OBJECTS)' > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

$(BUILD)/contracts.gen.c $(BUILD)/contracts.gen.h &: contracts.json $(BARE_HOME)/tools/contracts.py | $(BUILD)
	$(PYTHON) $(BARE_HOME)/tools/contracts.py $< $(BUILD)

MIGRATIONS = $(wildcard migrations/*.sql migrations/steps.json)
TEMPLATES = $(wildcard templates/*.html features/*/*.html)
$(BUILD)/migrations.list $(BUILD)/templates.list: FORCE | $(BUILD)
	@printf '%s\n' $(if $(filter migrations.list,$(@F)),$(MIGRATIONS),$(TEMPLATES)) > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

$(BUILD)/migrations.gen.c: $(BUILD)/migrations.list $(MIGRATIONS) $(BARE_HOME)/tools/embed.py
	$(PYTHON) $(BARE_HOME)/tools/embed.py $@ --migrations migrations

ifeq ($(BROWSER),1)
assets: $(BUILD)/chat.assets.c
endif

PWA_SOURCES := $(shell find ../pwa/src -type f | sort)
PWA_PUBLIC := $(wildcard ../pwa/public/*)
$(BUILD)/pwa.list: FORCE | $(BUILD)
	@printf '%s\n' $(PWA_SOURCES) $(PWA_PUBLIC) > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

TAILWIND ?= $(BARE_HOME)/tools/frontend/node_modules/.bin/tailwindcss
TAILWIND_STAMP = $(BARE_HOME)/tools/frontend/node_modules/.package-lock.json
$(TAILWIND_STAMP): $(BARE_HOME)/tools/frontend/package-lock.json
	npm --prefix $(BARE_HOME)/tools/frontend ci --no-audit --no-fund

$(BUILD)/app.css: $(BUILD)/templates.list $(BUILD)/pwa.list ../pwa/styles/app.css ../pwa/styles/icons.css $(filter %.js,$(PWA_PUBLIC)) $(PWA_SOURCES) $(TEMPLATES) $(TAILWIND_STAMP)
	NODE_PATH=$(abspath $(BARE_HOME)/tools/frontend/node_modules) $(TAILWIND) -i ../pwa/styles/app.css -o $@ --minify

$(BUILD)/dev.o: $(BARE_HOME)/tools/scaffolds/reload/dev.c $(BUILD)/configuration
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/%.o: %.c $(BUILD)/contracts.gen.h $(BUILD)/configuration
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/%.gen.o: $(BUILD)/%.gen.c $(BUILD)/configuration
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BARE_LIB): FORCE
	$(MAKE) -C $(BARE_HOME) BUILD=$(BARE_LIB_DIR) PROFILE=$(LIB_PROFILE) TLS=$(TLS) NETWORK=$(NETWORK) IMAGES=$(IMAGES) CC="$(CC)" CFLAGS="$(filter-out -std=c17 -Wall -Wextra -Wpedantic -Werror -pthread,$(CFLAGS))" $@

$(BUILD)/supersimplechat: $(BUILD)/main.o $(OBJECTS) $(BARE_LIB)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

# bare CLI and existing development scripts discover build/app.
$(BUILD)/app: $(BUILD)/supersimplechat
	ln -sfn supersimplechat $@

$(BUILD)/app-test: $(BUILD)/tests.o $(filter-out $(BUILD)/chat.o $(BUILD)/links.o $(BUILD)/live.o $(BUILD)/push.o,$(OBJECTS)) $(BARE_LIB)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

check: $(BUILD)/app
	$(PYTHON) $(BARE_HOME)/tools/contracts.py contracts.json $(BUILD) --check
	$(BUILD)/app check
	$(BUILD)/app openapi > $(BUILD)/openapi.json

test: check $(BUILD)/app-test
	$(BUILD)/app-test
	$(PYTHON) ../tests/html_check.py

-include $(OBJECTS:.o=.d) $(BUILD)/main.d $(BUILD)/tests.d

$(BUILD)/main.o: ../package.json
$(BUILD)/main.o: CPPFLAGS += -DCHAT_SVELTE_VERSION='"$(shell $(PYTHON) -c "import json; print(json.load(open('../package.json'))['devDependencies']['svelte'])")"'

../node_modules/.package-lock.json: ../package.json ../package-lock.json
	npm --prefix .. ci --no-audit --no-fund

$(BUILD)/assets.gen.c: $(BUILD)/templates.list $(TEMPLATES) $(BUILD)/app.css $(BARE_HOME)/tools/embed.py
	$(PYTHON) $(BARE_HOME)/tools/embed.py $@ --templates templates --css $(BUILD)/app.css

$(BUILD)/pwa.version: FORCE | $(BUILD)
	@printf '%s\n' '$(VERSION)' > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

$(BUILD)/chat.assets.c: $(BUILD)/pwa.list $(BUILD)/pwa.version $(PWA_SOURCES) $(PWA_PUBLIC) ../pwa/build.mjs ../node_modules/.package-lock.json $(BUILD)/app.css $(BARE_HOME)/tools/embed.py
	cd .. && node pwa/build.mjs "$@" "$(BUILD)/app.css" "$(BARE_HOME)/tools/embed.py" $(PYTHON)

$(BUILD)/chat.assets.o: $(BUILD)/chat.assets.c $(BUILD)/configuration
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
