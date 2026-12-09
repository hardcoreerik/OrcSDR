#pragma once

// Background SD writes for the pager. On the main loop these held the screen and touch for seconds at a time: the page
// log append took about 3.5 s on a Tab5 and ran every few seconds on a busy channel.
//
// One low-priority task. It runs `service_log` about twice a second (that function decides whether anything is due) and
// writes whole files handed to post_file().

#include <cstddef>
#include <cstdint>

namespace orcsdr::pager_sd {

// Creates the task on the first call. False means there is no task and the caller keeps writing inline.
bool start(void (*service_log)());

// Replaces `path` with `data`, which must come from heap_caps_malloc and is freed here. A newer post replaces one that
// has not been written yet. Writes inline if the task was never started. The card must already be mounted.
// Returns a number identifying this write (never 0), for result().
uint32_t post_file(const char* path, char* data, size_t size);

// True once the write numbered `id`, or a later one, has finished; *ok then says whether the latest finished write
// reached the card intact (opened, every byte written, closed).
bool result(uint32_t id, bool* ok);

// Restores `path` from the backup a reset left behind mid-replacement. Call before reading a file written by post_file().
// False means a backup exists but could not be restored; the caller should retry later and not overwrite it.
bool recover_file(const char* path);

// Waits up to `timeout_ms` for a posted file to reach the card. Call before a restart so an acknowledged save is not lost.
void drain(uint32_t timeout_ms);

}  // namespace orcsdr::pager_sd
