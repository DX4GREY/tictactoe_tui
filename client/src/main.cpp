// main.cpp — TicTacToe TUI client entry point.
#include <cstdio>

#include "app.h"
#include "crypto.h"

int main() {
  if (!sec::init()) {
    std::fprintf(stderr, "Failed to initialize ViChaos crypto.\n");
    return 1;
  }
  App app;
  const int rc = app.run();
  sec::cleanup();
  return rc;
}
