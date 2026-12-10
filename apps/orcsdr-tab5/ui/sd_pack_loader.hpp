#pragma once

// Loads the SD database pack after boot, on a low-priority task, so startup does not wait for the
// card. Until it finishes the built-in list answers.
namespace orcsdr::sd_pack_loader {

// Starts the load (once). Runs it on the caller when the task cannot be created.
void start();
// True the first time it is called after the load finished: lists built from the database should
// be built again.
bool take_finished();

}  // namespace orcsdr::sd_pack_loader
