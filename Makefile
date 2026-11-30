# ============================================================================
#  TicTacToe TUI  —  root Makefile
#  Builds both client (TUI game) and server (TCP matchmaking).
#
#    make            # build all -> bin/tictactoe, bin/tictactoe-server
#    make client     # build client only
#    make server     # build server only
#    make run-server # run server (port 7070)
#    make run-client # run client
#    make clean
# ============================================================================

CXX      ?= g++
CXXSTD   ?= -std=c++17
OPT      ?= -O2
WARN     ?= -Wall -Wextra
CPPFLAGS ?=
LDFLAGS  ?=
LDLIBS   ?= -pthread

CLIENT_DIR := client
SERVER_DIR := server
BUILD_DIR  := build
BIN_DIR    := bin

CLIENT_SRC := $(wildcard $(CLIENT_DIR)/src/*.cpp)
SERVER_SRC := $(wildcard $(SERVER_DIR)/src/*.cpp)

CLIENT_OBJ := $(patsubst $(CLIENT_DIR)/src/%.cpp,$(BUILD_DIR)/client/%.o,$(CLIENT_SRC))
SERVER_OBJ := $(patsubst $(SERVER_DIR)/src/%.cpp,$(BUILD_DIR)/server/%.o,$(SERVER_SRC))

CLIENT_BIN := $(BIN_DIR)/tictactoe
SERVER_BIN := $(BIN_DIR)/tictactoe-server

ALL_OBJ := $(CLIENT_OBJ) $(SERVER_OBJ)
DEPS    := $(ALL_OBJ:.o=.d)

.PHONY: all client server clean distclean run-client run-server check help

all: client server

client: $(CLIENT_BIN)
server: $(SERVER_BIN)

$(CLIENT_BIN): $(CLIENT_OBJ) | $(BIN_DIR)
	$(CXX) $(CLIENT_OBJ) -o $@ $(LDFLAGS) $(LDLIBS)
	@echo "  [client] -> $@"

$(SERVER_BIN): $(SERVER_OBJ) | $(BIN_DIR)
	$(CXX) $(SERVER_OBJ) -o $@ $(LDFLAGS) $(LDLIBS)
	@echo "  [server] -> $@"

$(BUILD_DIR)/client/%.o: $(CLIENT_DIR)/src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXSTD) $(OPT) $(WARN) $(CPPFLAGS) -MMD -MP -I$(CLIENT_DIR)/src -c $< -o $@

$(BUILD_DIR)/server/%.o: $(SERVER_DIR)/src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXSTD) $(OPT) $(WARN) $(CPPFLAGS) -MMD -MP -I$(SERVER_DIR)/src -c $< -o $@

$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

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
	@sed -n '2,14p' Makefile

-include $(DEPS)
