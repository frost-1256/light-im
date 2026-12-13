# 軽さの測り方と結果（2026-12-13）

light-im は「Sweet IME の数倍軽い」ことを目標にしている。ここでは何を「軽い」と
呼ぶか、どう測ったか、どこまで来たかをまとめる。

## 何を測るか

どれも同じマシン、同じ入力、同じ手順で Sweet IME と light-im を並べて測る。

- **メモリ**: IME のプロセス（と、それが起動した子プロセス）の PSS。辞書を読んだ直後と、
  例文を打ち終えた後。fcitx5 ではアドオンが fcitx5 本体と同じプロセスに入るので、
  fcitx5 だけの PSS（約 5.4 MB）を含んだ値になる。
- **ディスク**: インストールされる辞書と、strip 済みのバイナリ。
- **起動**: IME に切り替えてから最初の変換が終わるまで。
- **CPU**: 例文をすべて打つあいだに IME 側で使った CPU 時間をキー数で割ったもの。

Sweet IME は AI モデル無し（`--no-default-features` 相当、cloud も無効）でビルドした。
fcitx5 版は「プロセス内」（`SWEET_IME_CORE=inproc`）と「別プロセスのコアサーバ」の両方を測った。

### 手順

例文は `kyouhaamegahutteiru` のようなローマ字 261 文（5,302 キー）。1 文ごとに
ローマ字を打ち、Space で変換、Enter で確定する。辞書はどちらも tmpfs に置いて
ディスクの速さを除いた。値は 3 回のうちの中央値。

- fcitx5: `tools/bench/bench_fcitx5.cpp`。fcitx5 をテスト用フロントエンドごとプロセス内で動かし、
  `/proc/self/smaps_rollup` を読む。
  `bench_fcitx5 --addon-dir DIR --data-dir DIR --im lightim --corpus FILE`
- IBus: `tools/bench/bench_ibus.cpp` と `bench_ibus.sh`。専用のセッションバスと ibus-daemon を立て、
  クライアントの入力コンテキストから打ち込み、エンジンのプロセス（と子プロセス）を測る。
  `LIGHTIM_DICT=... tools/bench/bench_ibus.sh build/frontends/ibus/bench_ibus lightim.xml lightim ibus-engine-lightim corpus.txt`

どちらのベンチも IME の名前を引数に取るので、Sweet IME もまったく同じ方法で測れる。

## 結果

v1 は軽量化前の light-im（8bb299e）、light は今回のブランチ。

### fcitx5

| | Sweet（プロセス内） | Sweet（コアサーバ） | light-im v1 | light-im | Sweet 比 |
|---|---:|---:|---:|---:|---:|
| 打鍵後の PSS（fcitx5 込み） | 76.2 MB | 80.1 MB | 75.1 MB | **26.7 MB** | 2.9〜3.0 倍軽い |
| 同上（fcitx5 本体の 5.4 MB を引いた IME の分） | 70.8 MB | 74.7 MB | 69.7 MB | **21.3 MB** | 3.3〜3.5 倍 |
| 辞書を読んだ直後の PSS | 11.5 MB | 15.3 MB | 6.8 MB | 8.1 MB | 1.4〜1.9 倍 |
| ページフォールト（打鍵後まで） | 22,755 | 770 | 17,795 | 5,718 | — |
| 切り替え〜最初の変換 | 14〜21 ms + 3〜7 ms | | 0.8 ms + 0.3 ms | 1.1 ms + 0.3 ms | 約 10 倍速い |
| 1 キーあたりの CPU | 574 µs | 531 µs | 212 µs | **303 µs** | 1.8〜1.9 倍 |
| ローマ字 1 キーの処理（平均） | 560 µs | 569 µs | 9 µs | 11 µs | 約 50 倍 |
| Space での変換（平均） | 1.4 ms | 0.9 ms | 4.1 ms | 6.3 ms | **Sweet の方が速い** |

### IBus（エンジンのプロセス）

| | Sweet（プロセス内） | light-im v1 | light-im | Sweet 比 |
|---|---:|---:|---:|---:|
| 打鍵後の PSS | 72.4 MB | 72.2 MB | **23.8 MB** | 3.0 倍軽い |
| 1 キーあたりの CPU（IBus の D-Bus 処理込み） | 1,410〜1,480 µs | 780〜860 µs | 850〜920 µs | 約 1.6 倍 |

### ディスク

| | Sweet IME | light-im v1 | light-im | Sweet 比 |
|---|---:|---:|---:|---:|
| 辞書 | 86.6 MB | 76.0 MB | **22.9 MB** | 3.8 倍小さい |
| fcitx5 アドオン（strip 済み） | 14.6 MB（+ コアサーバ 8.2 MB） | 525 KB | **422 KB** | 35 倍 |
| IBus エンジン（strip 済み） | 14.5 MB | 478 KB | **413 KB** | 35 倍 |
| fcitx5 で入れるもの合計 | 101〜109 MB | 76.5 MB | **23.3 MB** | 4.3〜4.7 倍 |

### 変換の結果と精度

辞書の形式を変えても、変換結果は v1 と 1 文字も変わらない（評価用の全文の 5-best と
タイポ補正の出力を比較して一致）。精度も同じ。

| 評価セット | v1 | light-im |
|---|---:|---:|
| everyday | 207/208 (99.5%) | 207/208 (99.5%) |
| holdout | 114/124 (91.9%) | 114/124 (91.9%) |
| newwords | 47/53 (88.7%) | 47/53 (88.7%) |
| Mozc evaluation.tsv | 487/614 (79.3%) | 487/614 (79.3%) |

## 何をしたか

1. **辞書の新形式（LIMDIC02）**。読みを 1 バイト符号（254 文字）にし、32 語ごとの
   前方一致圧縮、品詞の組の番号、コストの差分、表記の「読みと同じ／カタカナ／語幹＋数文字」
   の区別で 76 MB → 22.9 MB。連接コスト表は行ごとにビットマップで圧縮。
   語彙は一語も削っていない。
2. **引くときの速さを取り戻す**。前回の検索位置からの再開、読みの符号化の使い回し、
   ブロック頭の 8 バイト比較、連接コストの 128 KiB のキャッシュ、ビタビでの
   「品詞ごとの最良の前ノード」のメモ。どれも結果は変わらない。
3. **バイナリを小さく**。シンボルを隠し（fcitx5 アドオンはファクトリだけを公開）、
   使わないコードをリンク時に捨てる。エンジンの学習履歴の読み書きを iostream から
   stdio に替え、C++ のロケール処理を持ち込まないようにした。

## OS のライブラリへの依存（`LIGHTIM_STATIC_RUNTIME`）

`-DLIGHTIM_STATIC_RUNTIME=ON` で IBus エンジンと light-cli・light-dictc に libstdc++ と libgcc を
静的にリンクする。fcitx5 アドオンは対象外: fcitx5 自体が C++ で libstdc++ を読み込んでおり、
アドオンは fcitx5 と C++ のオブジェクトをやり取りするので、別の libstdc++ を抱えると危なく、
減るものもない。

| バイナリ | 共有（既定） | 静的 | 依存（NEEDED） |
|---|---:|---:|---|
| ibus-engine-lightim | 413 KB | 532 KB | 共有: libibus, libgobject, libglib, **libstdc++, libgcc_s**, libm, libc / 静的: libibus, libgobject, libglib, libm, libc |
| light-cli | 537 KB | 1,144 KB | 共有: **libstdc++, libgcc_s**, libm, libc / 静的: libm, libc |
| light-dictc | 174 KB | 773 KB | 共有: **libstdc++, libgcc_s**, libc / 静的: libc |
| lightim.so（fcitx5） | 422 KB | （常に共有） | libFcitx5Core, libFcitx5Utils, libstdc++, libgcc_s, libm, libc |

参考: Sweet IME は fcitx5 アドオンが libFcitx5Core, libFcitx5Config, libFcitx5Utils, libstdc++,
libgcc_s, libm, libc、IBus エンジンが libibus, libgobject, libglib, libgcc_s, libm, libc
（Rust の標準ライブラリは静的）。

- エンジンが iostream を使わなくなったので、静的にしても IBus エンジンは +119 KB で済む
  （iostream を使っていたときは +1.1 MB）。ツールは評価や辞書作成に iostream と regex を
  使うので +0.6 MB ほど増える（打鍵中には動かない）。
- IBus エンジンの打鍵後 PSS は静的で 23.2 MB、共有で 23.8 MB。ただしこれは libstdc++ を
  ほかのプロセスと分け合っていない測定環境での差で、デスクトップでは libstdc++ は
  ほぼ必ずほかのプロセスが読み込んでいるので、差はほとんど無いか静的の方が少し重い。
- 静的にすると新しめの `GLIBCXX_*` を要求しなくなるが、glibc のバージョン要求は残る。
  古い環境で動かしたいなら、結局その環境（またはそれより古い glibc）でビルドする必要がある。
- RHEL 8 では `libstdc++.a` は既定のリポジトリに無く、CodeReady Builder（Rocky/Alma では
  PowerTools）の `libstdc++-static` が要る。

**既定は共有のまま（OFF）にした。** 打鍵中のメモリも速さもほぼ変わらず、
OS の libstdc++ の更新（修正）がそのまま効き、RHEL 8 で追加のパッケージ無しにビルドできるため。
一つのバイナリを複数の環境に配りたいときだけ ON にする。

### 試して採らなかったもの

- **LTO**: バイナリはさらに 25〜35% 小さくなるが、変換の命令数が約 26% 増えた
  （インライン化の判断が変わるため）。古い CPU での速さを優先して使わない。
- **`-Os`（MinSizeRel）**: アドオン 330 KB・IBus エンジン 265 KB まで縮むが、1 キーの CPU が
  15〜25% 増える。同じ理由で既定にはしない。小ささを最優先したい配布向けには
  `-DCMAKE_BUILD_TYPE=MinSizeRel` で選べる。

## まだ数倍になっていないところ

- **1 キーあたりの CPU は Sweet の約 0.55 倍（1.6〜1.9 倍軽い）にとどまる**。ローマ字の処理は
  約 50 倍軽いが、Space での変換で Sweet より時間を使う（平均 6.3 ms 対 0.9〜1.4 ms）。
  変換時のタイポ補正（最大 60 ms まで候補を試す）が大半で、v1 の時点でも同じ傾向
  （4.1 ms）。新しい辞書形式は引くときに解凍するので、v1 より 1.3〜1.5 倍遅くなっている。
  数倍にするには、タイポ補正の候補の絞り込み（いま最も重い）を見直す必要がある。
  なお時間切れの上限があるため、古い CPU ではタイポ補正が試せる候補が減る。
- **メモリは約 3 倍**。残りのほとんどは辞書のうち打鍵で触れた部分（約 20 MB）。
  これ以上は語彙を削るか、コストの表し方をさらに詰めることになる。語彙を削ると精度が
  落ちるので、今回はしていない（Sweet の辞書は 203 万語、light-im は 122 万語で、
  もともと Sweet の方が語彙が多い）。
