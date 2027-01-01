`jog_expected.txt` was recorded from the Modulus code, not written by hand.

`jog_input.txt` holds scenarios (`S <name> <mode> <step index> <counts per click>`) made of 10 ms
polls (`T <ms> <counts> <I = Idle, R = Run>`). They were run through `ext_encoder.poll()` in
Modulus-Firmware at commit 26e0ca9 with its default settings, built with Zig 0.16.0, and every
message it sent was written out with the time of the poll.

The test compares the distance between cancels and the times of the cancels, not each line, because Jog3K
merges clicks. The scenarios with reversals are left out, because Jog3K cancels the jog there and Modulus does not.

Only the step scenarios are kept. The feed in fast and slow mode is not taken from Modulus, see `wheel_jog.h`.
