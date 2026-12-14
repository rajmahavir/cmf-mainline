# Own Mesa patches

`build-mesa.sh` applies every `*.patch` here, in name order, after the five titan2-tools
fixes. Each patch must say in its message what it changes, the benchmark scene or test
that shows the gain, and the measured before/after on the phone (`gpu/bench/`). Patches
taken from Mesa main keep their author and `Part-of:` line.
