#pragma once

// Background SD writes for the pager. On the main loop these held the screen and touch for seconds at a time: the page
// log append took about 3.5 s on a Tab5 and ran every few seconds on a busy channel.
//
// One low-priority task. It runs `service_log` about twice a second (that function decides whether anything is due) and
// writes whole files handed to post_file().

#include <cstddef>

namespace orcsdr::pager_sd {

// Creates the task on the first call. False means there is no task and the caller keeps writing inline.
bool start(void (*service_log)());

// Replaces `path` with `data`, which must come from heap_caps_malloc and is freed here. A newer post replaces one that
// has not been written yet. Writes inline if the task was never started. The card must already be mounted.
void post_file(const char* path, char* data, size_t size);

}  // namespace orcsdr::pager_sd
