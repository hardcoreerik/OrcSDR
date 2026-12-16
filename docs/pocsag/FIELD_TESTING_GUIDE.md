# POCSAG field test

Do not share message text or addresses. Send only the status values and screen photos with messages out of view.

1. Note the firmware version and the dongle model printed on the dongle.
2. PAGERS, SINGLE mode, baud AUTO, polarity AUTO, on the frequency the handheld hears.
3. Start with the handheld's antenna and position. Keep the handheld away from the dongle.
4. Wait through several pages heard on the handheld, then photograph the SIGNAL tab.

| What the SIGNAL tab shows | Likely meaning |
| --- | --- |
| Never locks | Signal too weak, wrong frequency, or a strong neighbour 12.5 kHz away |
| Locks, many uncorrectable codewords | Weak or distorted signal, or gain overload |
| Locks, valid codewords, no messages | Only idle words or unreadable addresses were received |
| Messages shown with odd symbols | Tap CHARSET until accented letters read correctly (new pages only) |

Over USB, `RTL_POCSAG STATUS` prints the same counters without message text.
