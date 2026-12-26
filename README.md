# stest2

An experiment: running another console's program on the PS3 by translating its code ahead of time. It is not usable yet.

No game or part of one is in this repository. The translated code is made on your own computer from your own disc.

`ps3/gx` is the renderer of [mkwps3](https://github.com/rooklz/mkwps3) by rooklz, with changes. Licence: GPL-3.0 or later (LICENSE), other notices are next to the files they are about.

What the program knows about its game comes from [Garigari](https://github.com/SMGCommunity/Garigari) (names and addresses, CC0) and [Faceship](https://github.com/tangerineturtle1/Faceship) (GPL-3.0: the controller, the sound program, the parts that are skipped). The sound program (`ps3/src/dac.cpp`) also follows [Dolphin](https://github.com/dolphin-emu/dolphin)'s (GPL-2.0 or later). `tools/dac/check.sh` compares it with Faceship's.
