// GTA6-UltraFix launcher stub.
//
// The whole surface stays inside the fixedgpudlss runtime: argument parsing,
// mode dispatch, logging bootstrap and process elevation are handled by
// fgd::runCli. Keeping this entry point intentionally anemic means the mod
// exe and the toolkit exe share one behavioural contract — if the CLI's
// handoff ever changes, both binaries keep the same front door.
#include "fixedgpudlss/Cli.hpp"

int main(int argc, char** argv) {
    return fgd::runCli(argc, argv);
}
