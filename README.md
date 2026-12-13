# light-im

> Sweet IME が「最新の環境で軽く快適に」だったのを、light-im は「古い環境でも軽く快適に」。
> 多少上級者向き。

Sweet IME aims to be light and comfortable on current systems; light-im aims
to be light and comfortable on old ones too, and is a little more for
experienced users. It uses about a third of Sweet IME's memory while typing
and a quarter of its disk space (see `docs/LIGHTWEIGHT.md`).

A light Japanese input method for Linux, written in C++17. The conversion
engine is a port of [Sweet IME](https://github.com/frost-1256/sweet-ime)'s
engine (romaji input, Mozc-dictionary lattice conversion with bunsetsu,
learning, and typo correction at conversion time). It has two front ends,
fcitx5 and IBus, which share the engine; the input behaviour lives in the
engine so both act the same.

The plan and its decisions are in `docs/PLAN.md`.

## Build

```sh
scripts/fetch-mozc.sh                       # Mozc dictionary_oss -> third_party/mozc
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr \
      -DLIGHTIM_MOZC_DIR=$PWD/third_party/mozc/src/data/dictionary_oss
cmake --build build
ctest --test-dir build --output-on-failure
sudo cmake --install build                  # fcitx5 addon, system.dict, light-cli
fcitx5 -r                                   # fcitx5: restart, then add light-im in fcitx5-configtool
ibus restart                                # IBus: restart, then add light-im (Japanese) in the settings
```

Needs CMake 3.16+ and a C++17 compiler (GCC 8+ or Clang 7+). Each front end
is built when its development files are found: Fcitx5Core 5.0+ (with
extra-cmake-modules) for fcitx5, and ibus-1.0 1.5.19+ (with pkg-config) for
IBus. `-DLIGHTIM_FCITX5=ON|OFF` and `-DLIGHTIM_IBUS=ON|OFF` force either.
The oldest targets are RHEL 8 and 9; their standard input framework is IBus,
and fcitx5 is not packaged for them.
`-DLIGHTIM_STATIC_RUNTIME=ON` links libstdc++ and libgcc into the IBus
engine and the tools (not the fcitx5 add-on); it is off by default, and on
RHEL 8 it needs `libstdc++-static` from CodeReady Builder.
The prefix must be the one fcitx5 and IBus were installed to (usually
`/usr`), or they will not find light-im.

## Try it without fcitx5

```sh
build/light-cli --dict build/system.dict convert kyouhaiitenkidesune
build/light-cli --dict build/system.dict typo kakuynin
build/light-cli --dict build/system.dict keys 'watashihagakkouniikimasu{space}{right}{s-left}'
```

To measure conversion accuracy on a test set (Mozc's evaluation.tsv format):

```sh
build/light-cli --dict build/system.dict --no-history eval eval/holdout.tsv
```

## Keys

| Key | Composing | Converting |
| --- | --- | --- |
| Space | convert | next candidate (opens the list) |
| Shift+Space, Up | | previous candidate |
| Enter | commit kana | commit |
| Escape | clear | close list, then back to kana |
| Left / Right | move the caret | move between bunsetsu |
| Shift+Left / Shift+Right | | shorten / lengthen the bunsetsu |
| 1–9 | | pick from the list |
| F6–F10 | hiragana, katakana, half-width katakana, full-width and half-width letters | same |

When a reading looks mistyped (for example `kakuynin`), Space converts the
corrected reading (確認). Escape then Space converts it as typed.

Learning is kept in `$XDG_DATA_HOME/light-im/history.tsv`.

## Licenses

light-im is MIT licensed (see `LICENSE`), including the code ported from
Sweet IME. `system.dict` is built from Mozc's dictionary_oss: see
`licenses/mozc-LICENSE.txt` (BSD-3-Clause, Google) and
`licenses/mozc-dictionary_oss-README.txt` (IPAdic and other notices), which
are installed with it. `data/` and `eval/everyday.tsv`, `eval/newwords.tsv` come from Sweet IME (MIT).
