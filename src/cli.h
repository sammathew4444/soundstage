#pragma once

// The command line, for scripts, key bindings and agents: everything but
// `open` (or no arguments), which opens the window. It needs no display.
namespace cli {

// Whether these arguments are a command rather than a request for the window.
bool isCommand(int argc, char **argv);
// Runs the command and returns the exit code: 0, or 1 with the error on stderr.
int run(int argc, char **argv);

} // namespace cli
