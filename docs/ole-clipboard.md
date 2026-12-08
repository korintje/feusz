# Edit > Copy (Ctrl+C) が出すクリップボードの形式と Office の挙動

Feusz の Ctrl+C は、他のアプリに貼り付けるための形式を複数クリップボードに載せる。
この文書には次のことをまとめる。

- 何を載せているか
- Word と PowerPoint がそれをどう扱うか（実測）
- その結果、どう判断したか

Windows 専用の機能である（plan §7.5 段階 3）。

## 1. 現在の動作（概要）

| 操作 | Word / PowerPoint で Ctrl+V | 「形式を選択して貼り付け」で選べるもの |
|---|---|---|
| Edit > Copy (Ctrl+C) | Feusz Plot オブジェクト（ダブルクリックで Feusz で編集） | Feusz Plot オブジェクト、図（拡張メタファイル）、デバイスに依存しないビットマップ、ビットマップ |
| Edit > Copy as Image | 図（SVG または PNG。アプリが選ぶ） | SVG、PNG、EMF、ビットマップなど |

- Ctrl+C で Office に貼った図は、ダブルクリックで編集できることを優先している。
- Office で PNG や SVG として貼りたいときは「Copy as Image」を使う。
- Office 以外のアプリ（ペイント、ブラウザ、チャットなど）は、Ctrl+C でも PNG（`image/png`）やビットマップを受け取れる。

## 2. Ctrl+C が載せる形式

コピーされるのは「コピーした部分」だけである。

- ページを選んでいればそのページ。
- ウィジェットを選んでいれば、それを含む領域を切り出した1ページの文書（`src/render/excerpt.*`）。
- 複数ページにまたがる選択では、Feusz 内部向けの形式しか載せず、ステータスバーでそう伝える。

| クリップボード形式（名前） | 中身 | 作るところ |
|---|---|---|
| `Embed Source` | OLE オブジェクトの IStorage（文書と EMF の表示） | `src/app/oleclipboard.cpp`, `src/olestorage/plotstorage.cpp` |
| `Object Descriptor` | OBJECTDESCRIPTOR（クラス、大きさ、型名） | 同上 |
| `CF_ENHMETAFILE` (14) | 表示用 EMF | `src/app/imageclipboard.cpp`（`EmfConverter`） |
| `image/png` | PNG（エクスポート設定の DPI。6400 万画素を超えると解像度を下げる） | `PageImageMime` |
| `CF_DIB` / `CF_BITMAP` など | ビットマップ（Qt の画像変換） | `PageImageMime`（Qt） |
| `text/x-vnd.veusz-widget-3` | Veusz 互換のウィジェット（Feusz・Veusz へ貼り戻す用） | `MainWindow::copySelected` |

**Copy as Image だけが載せるもの**

- `image/svg+xml`（SVG）
- Office 向けの名前 `PNG`

### 実装上の注意

- **形式の並び順:** Qt は `QMimeData::formats()` の順でクリップボードに形式を並べる（Qt の `QWindowsMimeRegistry::allFormatsForMime`）。OLE オブジェクトは EMF より先に載せる（`setData` の順を守る）。後述のとおり Office はこの順を見ないが、他の OLE コンテナのためにそうしている。
- **作るタイミング:** PNG・ビットマップ・SVG は、貼り付けられたときに作る（遅延生成）。
- **Feusz 終了時:** Feusz を閉じると `OleFlushClipboard` で全形式が実体化される。Qt は BMP・JPEG・PPM などの画像形式も自動で足す。
- **サイズ上限:** 文書や EMF が 64 MiB（`ole::maxStreamBytes`）を超えると、OLE オブジェクトは載せず画像だけになる。ステータスバーでそう伝える。
- **登録の確認:** コピーのたびにレジストリだけを読んで（待ち時間なし）、`feusz_ole` の登録を確かめる。次の場合はステータスバーで知らせる。自動登録はしない。
  - 登録されていない
  - 登録先の exe が存在しない
  - 登録先が別の Feusz のもの

## 3. Word と PowerPoint が貼る形式（実測）

### 環境と方法

- **環境:** Microsoft 365（Word / PowerPoint 16.0.20625.20174）、Windows 11。2026-12-08 に測定。
- **方法:**
  1. テスト用の子プロセスに、形式の組み合わせを変えてクリップボードへ載せさせ、終了させる（`OleFlushClipboard` 済みの状態）。
  2. COM で起動した非表示の Word / PowerPoint に通常の貼り付け（`Range.Paste` / `Shapes.Paste`）をさせる。
  3. 貼られたものの種類を見る。

### 結果

表中の「OLE」は、OLE オブジェクト（`Embed Source` + `Object Descriptor`）と EMF を指す。

| OLE と一緒に載せた形式 | Word の Ctrl+V | PowerPoint の Ctrl+V |
|---|---|---|
| （なし） | **オブジェクト** | **オブジェクト** |
| `image/png` | **オブジェクト** | — |
| `CF_DIB`（ビットマップ） | **オブジェクト** | — |
| `PNG`（Office 向けの名前） | 図（PNG） | **オブジェクト** |
| `image/svg+xml` | グラフィック（SVG） | グラフィック（SVG） |
| `Embedded Object`（Embed Source と同じ storage）＋ PNG / SVG | 図 / グラフィック | — |
| オブジェクトを埋め込んだ RTF ＋ PNG ＋ SVG | **オブジェクト** | グラフィック（SVG） |
| オブジェクトを埋め込んだ RTF（画像なし、または PNG のみ） | — | テキストボックス |

（— は測っていない組み合わせ）

### 結果から分かったこと

- **並び順は効かない。** Word も PowerPoint も、コピー元が並べた形式の順を見ず、それぞれ独自の優先順位で貼る形式を選ぶ。`Embed Source` を先頭に置いても、Word は `PNG` があればそちらを貼る。
- **Word の優先順位:** RTF > SVG・`PNG` > OLE オブジェクト > EMF・ビットマップ。
  - Word が自分の埋め込みオブジェクトをコピーすると、RTF・PNG・`Embedded Object` などが載る（次節）。それでも Word に貼り戻すとオブジェクトになるのは、RTF の中にオブジェクトが入っているからである。
- **PowerPoint の優先順位:** SVG > OLE オブジェクト > `PNG`。RTF があると、それをテキストとして貼る。
- **Office が認識する名前:** Office が PNG・SVG と認識するのは `PNG` と `image/svg+xml` という名前だけである。
  - `image/png` は Office の「形式を選択して貼り付け」の一覧に出ない。
  - Office 以外の多くのアプリ（Qt アプリ、ブラウザなど）は `image/png` を読む。

### Office 自身がコピーしたとき

Feusz Plot オブジェクトを Word・PowerPoint に貼り、それを Word・PowerPoint 自身でコピーした。そのときのクリップボードの形式（`EnumClipboardFormats` の順、名前のない数字は標準形式）と、それを貼った結果を記す。測定の方法と環境は上と同じ。

**Word でコピーしたとき**

- 載った形式：`DataObject`, `Object Descriptor`, `Rich Text Format`, `HTML Format`, 14 (EMF), 3 (MFPICT), `PNG`, `JFIF`, `GIF`, `ActiveClipBoard`, 8 (DIB), 2 (BITMAP), `Embedded Object`, `Native`, `OwnerLink`, `Link Source`, `Link Source Descriptor`, `ObjectLink`, `Ole Private Data`, 17 (DIBV5)
- `Embed Source` と SVG は載らない。
- Word に貼るとオブジェクトになる（RTF に入ったオブジェクトによる）。
- PowerPoint に貼ると OLE オブジェクトにならない（Shape.Type = 1）。

**PowerPoint でコピーしたとき**

- 載った形式：`DataObject`, `Preferred DropEffect`, `InShellDragLoop`, `Embedded Object`, `Native`, `OwnerLink`, `Object Descriptor`, `PowerPoint 12.0 Internal Theme`, `PowerPoint 12.0 Internal Color Scheme`, `PowerPoint 12.0 Internal Shapes`, `Web Custom Format0`, `Web Custom Format Map`, `application/x-moz-custom-clipdata`, 2 (BITMAP), 14 (EMF), 3 (MFPICT), `Ole Private Data`, 8 (DIB), 17 (DIBV5)
- `PNG`・SVG・RTF・`Art::GVML ClipFormat` は載らない。
- PowerPoint にも Word にも、オブジェクト（`Feusz.Plot.1`）として貼られる。

**分かったこと**

- Office 自身のコピーにも、「両方の Ctrl+V でオブジェクトになり、PNG と SVG も選べる」ものはない。
  - Word のコピーは PowerPoint でオブジェクトにならず、SVG もない。
  - PowerPoint のコピーは両方でオブジェクトになるが、PNG と SVG を載せない。結果は案 A とほぼ同じである。
- PowerPoint は OLE オブジェクトのコピーに `Art::GVML ClipFormat`（図形のコピーに使う DrawingML の形式）を使わない。この形式に OLE オブジェクトを入れて両立させる経路は、手本がなく、形式も公開されていないので試さない。

## 4. 判断

**求めたこと**

- Ctrl+V では Feusz Plot オブジェクトが貼られる（ダブルクリックで編集できる）。
- 「形式を選択して貼り付け」では PNG と SVG も選べる。

**両立しない理由**

上の結果から、Word と PowerPoint の両方でこれを満たす形式の組み合わせはない。

- Word に PNG・SVG を選ばせるには、`PNG` か `image/svg+xml` が必要である。
- ところが、それがあると Word の Ctrl+V は図になる。これを避けるには RTF が要る。
- しかし RTF があると、PowerPoint の Ctrl+V はテキストボックスになる。また SVG があると、PowerPoint の Ctrl+V はグラフィックになる。
- とくに PowerPoint では、「形式を選択して貼り付け」に SVG を出すには `image/svg+xml` を載せるしかない。載せれば、Ctrl+V は SVG を選ぶ。

**この結論が言える範囲**

- **仕様:** Windows のクリップボードの資料が述べるのは、「コピー元は良い形式から順に並べ、貼る側は使える最初の形式を選ぶ」という慣習だけである。強制力はない。Office がどの形式を優先するかを定めた公開仕様は見当たらない。
- **言えること:** 「原理的に不可能」ではない。言えるのは、「この版の Office（16.0.20625.20174）では、公開された標準の形式の組み合わせでは実質的に両立しない」である。Office 自身のコピーにも両立する例はなかった（3 の「Office 自身がコピーしたとき」）。
- **残る不確実性:**
  - Office の版が変わると優先順位が変わりうる。
  - Office 専用の非公開形式（`Ole Private Data`、`Art::GVML ClipFormat` など）を真似る経路は試していない。手本となる Office の実例がなく、動いても Office の更新で壊れうるので、採らない。

**効果がないと判断して試さなかったこと**

- **Qt ではなく自前の IDataObject を `OleSetClipboard` に渡す:** Qt も内部で IDataObject を `OleSetClipboard` に渡している。Embed Source（`TYMED_ISTORAGE`）や EMF（`TYMED_ENHMF`）の渡し方も既に適切である。Office は載っている形式で貼る形式を決めるので、形式一覧（`EnumFormatEtc`）とデータを返すかどうか（`QueryGetData`・`GetData`）を食い違わせない限り、結果は変わらない。食い違わせる方法は `OleFlushClipboard` の後（Feusz を閉じた後）に挙動が変わるので採らない。
- **登録や表示キャッシュ（`MiscStatus`、`DataFormats\GetSet` など）を変える:** 実測で結果が変わったのは、載せる形式の組み合わせを変えたときだけだった。登録は、貼った後の表示と編集に効く。ただし、登録を変えながらの比較はしていない（未検証だが、関係は薄いと判断した）。

**検討した案**

| 案 | Word Ctrl+V | PowerPoint Ctrl+V | Office で PNG / SVG を選べるか | 判断 |
|---|---|---|---|---|
| A. OLE ＋ EMF ＋ `image/png` ＋ ビットマップ（SVG・`PNG` は Copy as Image へ） | オブジェクト | オブジェクト | 選べない（Copy as Image で） | **採用** |
| B. A ＋ RTF ＋ `PNG` ＋ SVG | オブジェクト | SVG グラフィック | 選べる | 不採用（PowerPoint で編集できない図になる） |
| C. A ＋ RTF ＋ `PNG` | オブジェクト | テキストボックス | PNG のみ | 不採用 |
| D. A ＋ `PNG` | PNG の図 | オブジェクト | PNG のみ | 不採用（Word で編集できない図になる） |
| E. 問い合わせてきたアプリに応じて、載せる形式を変える | ? | ? | ? | 不採用（下記） |

**採用した案:** A。Word・PowerPoint のどちらでも、Ctrl+V で編集できるオブジェクトが貼られることを優先した。Office で PNG・SVG を使いたいときは Copy as Image を使う。

**案 E を採らなかった理由**

- Office がクリップボードの形式一覧を、Feusz に直接問い合わせるとは限らない（OLE がクリップボードに載せた一覧を読むことがある）。
- Feusz を閉じた後は、一覧が固定される。
- 仕組みとしても無理がある。

### 試して戻した実装（参考）

案 B の RTF は、Word がコピーする RTF と同じ形で作った。将来、Word だけを使う運用にする場合などの参考として、形を記す。

```
{\rtf1\ansi{\object\objemb\objw<幅 twip>\objh<高さ twip>{\*\objclass Feusz.Plot.1}
{\*\objdata <OLE 1 データの16進>}
{\result{\pict\emfblip\picw<幅 HIMETRIC>\pich<高さ>\picwgoal<幅 twip>\pichgoal<高さ twip> <EMF の16進>}}}}
```

- `objdata` は、Embed Source と同じ IStorage を `OleConvertIStorageToOLESTREAM` で OLE 1 形式にしたものである。中身は、版 0x0501、埋め込み (2)、クラス名 `Feusz.Plot.1`、topic・item なし、storage 全体を native data として持つ。
- クリップボード形式名は `Rich Text Format`。

## 5. 関連する OLE 側の動作

- **登録（`feusz_ole -regserverperuser`）:** 次のキーを登録する。サーバーが動いていないときに OLE がオブジェクトについて答えるための情報である。
  - `MiscStatus`
  - `DataFormats\GetSet`（EMF、MFPICT）
  - `AuxUserType\2`・`\3`
  - `Verb\0`
  - `InprocHandler32`（ole32.dll）
  - `Insertable`
- **Word / PowerPoint の異常終了:** 編集中にコンテナ（Word など）のプロセスが終了すると、`feusz_ole` はすぐに接続を切る。Feusz は、保存がもう届かないことを表示する。
  - 呼び出し元のプロセスは、`CoGetCallerTID` で得たスレッドから求める。
  - 終了は `QWinEventNotifier` で待つ。
  - ToriGraph のように一定間隔でコンテナに問い合わせる方式は採らなかった。コンテナが固まっていると、その呼び出しも止まるためである。
  - `I_RpcBindingInqLocalClientPID` は、Word からの COM 呼び出しでは呼び出し元を返さなかったので使っていない。
- **大きさの変更:** `SetExtent` は自分の大きさ以外を拒む（オブジェクトの大きさはページの大きさ）。Word・PowerPoint とも、表示上の拡大縮小はでき、拡大縮小した図も編集・保存できることを確認した。

## 6. 再確認するときの注意

- Office の版が変わると、優先順位が変わる可能性がある。
- 表 3 を取り直すときは、非表示の Word / PowerPoint を COM で起動して貼り付けさせると、作業中の文書に触れずに済む。
- テスト用の子プロセス（`test_ole_clipboard --copy-and-exit`）が終了した直後は、クリップボードがほぼ空になることがあった。原因は未確定で、別のプロセスがクリップボードを開いていた可能性がある。測定では、`Embed Source` が載ったことを確かめてから貼り付けること。
