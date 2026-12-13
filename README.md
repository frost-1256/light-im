# light-im

A light Japanese input method for Linux, written in C++17. The conversion
engine is a port of [Sweet IME](https://github.com/frost-1256/sweet-ime)'s
engine (romaji input, Mozc-dictionary lattice conversion with bunsetsu,
learning, and typo correction at conversion time). The first front end is
fcitx5; the engine has no front-end dependency so IBus can follow.

The plan and its decisions are in `docs/PLAN.md`.

## Build

```sh
scripts/fetch-mozc.sh                       # Mozc dictionary_oss -> third_party/mozc
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr \
      -DLIGHTIM_MOZC_DIR=$PWD/third_party/mozc/src/data/dictionary_oss
cmake --build build
ctest --test-dir build --output-on-failure
sudo cmake --install build                  # fcitx5 addon, system.dict, light-cli
fcitx5 -r                                   # restart fcitx5, then add light-im in fcitx5-configtool
```

Needs CMake 3.16+, a C++17 compiler (GCC 8+ or Clang 7+), and for the
fcitx5 front end the Fcitx5Core development files (5.0+) and
extra-cmake-modules. `-DLIGHTIM_FCITX5=OFF` builds the engine and tools only.
The prefix must be the one fcitx5 was installed to (usually `/usr`), or
fcitx5 will not find the addon.

## Try it without fcitx5

```sh
build/light-cli --dict build/system.dict convert kyouhaiitenkidesune
build/light-cli --dict build/system.dict typo kakuynin
build/light-cli --dict build/system.dict keys 'watashihagakkouniikimasu{space}{right}{s-left}'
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
are installed with it. `data/` comes from Sweet IME (MIT).
