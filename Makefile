CXX ?= g++
CXXFLAGS ?= -O3 -std=c++17 -Wall -Wextra
BENCH_CXXFLAGS ?= -O3 -std=c++20 -Wall -Wextra

BUILD_DIR := build
CORE_BINS := $(BUILD_DIR)/dump_gram $(BUILD_DIR)/project_wanxiang $(BUILD_DIR)/blend_arpa
BENCH_BIN := $(BUILD_DIR)/bench_libime

.PHONY: all bench clean

all: $(CORE_BINS)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/dump_gram: src/dump_gram.cpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $< -o $@

$(BUILD_DIR)/project_wanxiang: src/project_wanxiang.cpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $< -o $@

$(BUILD_DIR)/blend_arpa: src/blend_arpa.cpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $< -o $@

bench: $(BENCH_BIN)

$(BENCH_BIN): bench/bench_libime.cpp | $(BUILD_DIR)
	@if pkg-config --exists LibIMEPinyin LibIMECore Fcitx5Utils 2>/dev/null; then \
		$(CXX) $(BENCH_CXXFLAGS) $< -o $@ $$(pkg-config --cflags --libs LibIMEPinyin LibIMECore Fcitx5Utils); \
	elif [ -d /usr/include/LibIME ] && [ -d /usr/include/Fcitx5/Utils ]; then \
		$(CXX) $(BENCH_CXXFLAGS) -I/usr/include/LibIME -I/usr/include/Fcitx5/Utils $< -o $@ -lIMEPinyin -lIMECore -lFcitx5Utils; \
	elif [ -d /usr/local/include/LibIME ] && [ -d /usr/local/include/Fcitx5/Utils ]; then \
		$(CXX) $(BENCH_CXXFLAGS) -I/usr/local/include/LibIME -I/usr/local/include/Fcitx5/Utils $< -o $@ -lIMEPinyin -lIMECore -lFcitx5Utils; \
	else \
		echo "Error: LibIME & Fcitx5Utils headers not found (/usr/include/LibIME, /usr/include/Fcitx5/Utils)." >&2; \
		echo "On Ubuntu/Debian: sudo apt install libimecore-dev libimepinyin-dev libfcitx5utils-dev libboost-dev" >&2; \
		exit 1; \
	fi

clean:
	rm -rf $(BUILD_DIR)
