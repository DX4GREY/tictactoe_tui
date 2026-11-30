# ============================================================================
#  TicTacToe TUI  —  root Makefile
#  Builds both client (TUI game) and server (TCP matchmaking) with ViChaos v3
#  AES-256-GCM encryption and X25519 end-to-end key exchange.
#
#    make            # build all -> bin/tictactoe, bin/tictactoe-server
#    make client     # build client only
#    make server     # build server only
#    make android-client # build Android APK -> bin/android.apk & android.apk
#    make test       # build and run crypto + protocol tests
#    make run-server # run server (port 7070)
#    make run-client # run client
#    make clean
# ============================================================================

CC       ?= gcc
CXX      ?= g++
CSTD     ?= -std=c11
CXXSTD   ?= -std=c++17
OPT      ?= -O2
WARN     ?= -Wall -Wextra
CPPFLAGS ?=
LDFLAGS  ?=
LDLIBS   ?= -pthread -lcrypto

CLIENT_DIR  := client
SERVER_DIR  := server
COMMON_DIR  := common
VICHAOS_DIR := common/vichaos
BUILD_DIR   := build
BIN_DIR     := bin

COMMON_INC  := -I$(COMMON_DIR) -I$(VICHAOS_DIR)/include

VICHAOS_SRC := $(VICHAOS_DIR)/src/vichaos.c \
               $(VICHAOS_DIR)/src/core/cipher.c \
               $(VICHAOS_DIR)/src/core/kdf.c \
               $(VICHAOS_DIR)/src/core/memory.c \
               $(VICHAOS_DIR)/src/utils/error.c
COMMON_CPP  := $(COMMON_DIR)/crypto.cpp

CLIENT_SRC  := $(wildcard $(CLIENT_DIR)/src/*.cpp)
SERVER_SRC  := $(wildcard $(SERVER_DIR)/src/*.cpp)

VICHAOS_OBJ := $(patsubst $(VICHAOS_DIR)/src/%.c,$(BUILD_DIR)/vichaos/%.o,$(VICHAOS_SRC))
COMMON_OBJ  := $(patsubst $(COMMON_DIR)/%.cpp,$(BUILD_DIR)/common/%.o,$(COMMON_CPP))
CLIENT_OBJ  := $(patsubst $(CLIENT_DIR)/src/%.cpp,$(BUILD_DIR)/client/%.o,$(CLIENT_SRC))
SERVER_OBJ  := $(patsubst $(SERVER_DIR)/src/%.cpp,$(BUILD_DIR)/server/%.o,$(SERVER_SRC))

SHARED_OBJ  := $(VICHAOS_OBJ) $(COMMON_OBJ)

CLIENT_BIN  := $(BIN_DIR)/tictactoe
SERVER_BIN  := $(BIN_DIR)/tictactoe-server
TEST_BIN    := $(BIN_DIR)/security-test

ALL_OBJ := $(SHARED_OBJ) $(CLIENT_OBJ) $(SERVER_OBJ)
DEPS    := $(ALL_OBJ:.o=.d)

.PHONY: all client server android-client test clean distclean run-client run-server check help

all: client server

client: $(CLIENT_BIN)
server: $(SERVER_BIN)

$(CLIENT_BIN): $(CLIENT_OBJ) $(SHARED_OBJ) | $(BIN_DIR)
	$(CXX) $(CLIENT_OBJ) $(SHARED_OBJ) -o $@ $(LDFLAGS) $(LDLIBS)
	@echo "  [client] -> $@"

$(SERVER_BIN): $(SERVER_OBJ) $(SHARED_OBJ) | $(BIN_DIR)
	$(CXX) $(SERVER_OBJ) $(SHARED_OBJ) -o $@ $(LDFLAGS) $(LDLIBS)
	@echo "  [server] -> $@"

$(TEST_BIN): tests/security_test.cpp $(SHARED_OBJ) | $(BIN_DIR)
	$(CXX) $(CXXSTD) $(OPT) $(WARN) $(CPPFLAGS) $(COMMON_INC) tests/security_test.cpp $(SHARED_OBJ) -o $@ $(LDFLAGS) $(LDLIBS)
	@echo "  [test]   -> $@"

$(BUILD_DIR)/vichaos/%.o: $(VICHAOS_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CSTD) $(OPT) -Wall $(CPPFLAGS) -MMD -MP -I$(VICHAOS_DIR)/include -c $< -o $@

$(BUILD_DIR)/common/%.o: $(COMMON_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXSTD) $(OPT) $(WARN) $(CPPFLAGS) -MMD -MP $(COMMON_INC) -c $< -o $@

$(BUILD_DIR)/client/%.o: $(CLIENT_DIR)/src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXSTD) $(OPT) $(WARN) $(CPPFLAGS) -MMD -MP $(COMMON_INC) -I$(CLIENT_DIR)/src -c $< -o $@

$(BUILD_DIR)/server/%.o: $(SERVER_DIR)/src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXSTD) $(OPT) $(WARN) $(CPPFLAGS) -MMD -MP $(COMMON_INC) -I$(SERVER_DIR)/src -c $< -o $@

$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

test: all $(TEST_BIN)
	@./$(TEST_BIN)

android-client:
	@bash android/build_apk.sh

run-client: client
	@./$(CLIENT_BIN)

run-server: server
	@./$(SERVER_BIN)

check: all
	@echo "Build OK."; ls -l $(CLIENT_BIN) $(SERVER_BIN)

clean:
	@rm -rf $(BUILD_DIR) $(BIN_DIR)
	@echo "  [clean] removed build/ bin/"

distclean: clean

help:
	@sed -n '2,16p' Makefile

-include $(DEPS)
