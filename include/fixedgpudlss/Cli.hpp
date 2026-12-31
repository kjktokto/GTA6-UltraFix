#pragma once

// Forward declarations for the CLI surface.
//
// runCli is implemented by the runtime; the launcher and the toolkit both
// call it, so do not add game-specific behaviour to this header.
// Cli — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

int runCli(int argc, char** argv);

} // namespace fgd
