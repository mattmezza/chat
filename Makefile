BARE_HOME ?= ../bare
BUILD ?= build
override BUILD := $(abspath $(BUILD))

.PHONY: all check test assets
all check test assets:
	$(MAKE) -C backend BARE_HOME="$(abspath $(BARE_HOME))" BUILD="$(BUILD)" $@

.PHONY: run demo
run: all
	$(BUILD)/supersimplechat migrate apply
	CHAT_BLOB_DIR="$(BUILD)/local-objects" $(BUILD)/supersimplechat serve

demo: all
	BARE_DB="$(BUILD)/demo.db" $(BUILD)/supersimplechat migrate apply
	BARE_DB="$(BUILD)/demo.db" $(BUILD)/supersimplechat seed
	CHAT_BLOB_DIR="$(BUILD)/demo-objects" CHAT_DEMO=1 BARE_DB="$(BUILD)/demo.db" $(BUILD)/supersimplechat serve

.PHONY: image
image:
	docker build --build-arg CHAT_VERSION="$(if $(VERSION),$(VERSION),dev-$(shell git rev-parse --short=12 HEAD))" -t supersimplechat:local .

.PHONY: release
release:
	@./tools/release.sh "$(name)"

.PHONY: www-build www-check www-release
www-build:
	npm --prefix www ci --no-audit --no-fund
	npm --prefix www run build

www-check: www-build
	npm --prefix www run check

www-release: www-check
	npm --prefix www exec -- wrangler deploy --cwd www
