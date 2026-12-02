# Two-minute demonstration

A fixed sequence for showing the project live. Each step names what to say
and what to point at. Run it once beforehand so every build is cached.

## 1. Everything at once (30 s)

```sh
make test-all
```

Say: one command builds firmware for two machines and a Linux host, builds four
Verilator models, and runs eight test platforms. A platform passes only if its
exit status and its printed results agree.

Point at: `qemu 13/0` and `soc 19/0` (the same framework on two machines),
`dmaregs 3008 checks` (hardware compared with a Python model).

## 2. One test source, two machines (20 s)

```sh
python3 tools/run_all.py --only qemu,soc --filter rand
```

Say: `test_rand_reproducible` is one source file in `fw/common`; it runs
unchanged on QEMU and on the Verilog SoC through a two-function hardware
abstraction layer.

## 3. A random test you can replay (20 s)

```sh
make test-soc TEST=dma_random SEED=1234
```

Point at: the seed in the output, the coverage table with no holes, the number
of copies. Say: any failure prints the command that reproduces it.

## 4. Do the tests catch bugs? (40 s)

```sh
python3 tools/mutate.py --only dma_wstrb_src,soc_dma_window_alias
cat build/mutation/report.md
```

Say: the tool puts a deliberate bug into a temporary copy of the Verilog and
reruns the tests. The full list of 19 bugs: 18 caught; the survivor was proved
equivalent by identical cycle counts.

## 5. Virtual memory on the model (10 s)

```sh
make test-qemu TEST=sv32
```

Say: supervisor mode with Sv32 page tables on QEMU: translation, a read-only
page raising a store page fault with the right address, and remapping that only
takes effect after `sfence.vma`. The SoC's processor has no MMU, so this is
model-only, and the README says so.

## If something fails during the demo

That is a demonstration too: open `build/logs/<platform>.log`, find the first
`FAIL:` line (file and line number), and explain how you would narrow it down.
