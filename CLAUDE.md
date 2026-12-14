# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

A terminal FoodPanda ordering kiosk in C++ (course final project, extending HW4/HW5). User-facing docs and the command list are in `README.md` (Traditional Chinese); the original HW5 spec is `docs/HW5-README.md`; the grading rules are `docs/final-project-grading-rules.pdf`.

## Course rules (a violation scores zero for the whole team)

From section 8 of the grading rules. They apply to product code (`include/`, `lib/`, `tools/cli/`):

- C++ standard library only (the project builds as C++17; the rules allow up to C++23). No third-party libraries, header-only ones included. No compiler extensions (`asm`, `#pragma`, `__attribute__`, `__builtin*`).
- gtest is allowed only in `tests/`; the `main` executable must not link it.
- No OS APIs (POSIX, Windows), no running external programs (`std::system`, `popen`, `exec*`).
- No network or external services, local databases included: the program must run fully offline. This is why the phone-menu QR code holds the menu as plain text, not a URL.
- External code snippets must be cited in a comment. Existing files use `Source: the course HW5 skeleton (see docs/HW5-README.md)`.
- UI is text-only in the terminal. ANSI escapes for color, clearing and cursor movement are allowed.

`make check` (`sh tools/check_rules.sh`) greps for the common violations. It also warns about non-ASCII characters in source files, so write UTF-8 text in sources as `\x` escapes, as the existing code and tests do.

## Commands

Run everything from the repository root: the program and some tests read `data/restaurants.csv` and `data/menus/` by relative path.

```sh
make                 # build ./main (objects in build/)
make test            # build and run all gtest tests (needs libgtest-dev)
make check           # course rule check; run before every submission
sh tools/smoke.sh    # build and drive ./main through a scripted session
./build/unit_tests --gtest_filter='QrTest.*'          # one suite
./build/unit_tests --gtest_filter='KioskTest.CommandsIgnoreCaseButNotesKeepIt'  # one test
printf '107\nA1x2\npay\n\nq\n' | ./main --no-clear --no-color   # scripted run, plain-text output
```

CMake works too: `cmake -S . -B build && cmake --build build && ctest --test-dir build`. Alternate compiler: `make CXX=clang++ BUILD=build-clang`.

Without `make` or an installed gtest, build directly with g++:

```sh
g++ -std=c++17 -O2 -Wall -Wextra -pedantic-errors -Iinclude -Ilib/Core $(find lib/Core -name '*.cpp') tools/cli/main.cpp -o main
# tests: add -Itests, the googletest include dir, gtest-all.cc and gtest_main.cc, all of tests/*.cpp, and -pthread
```

## Architecture

Three layers, wired together in `tools/cli/main.cpp`:

- **Model:** `Restaurant/` (filtering, sorting and owner updates, from HW4/HW5), `Menu/` (menu items and the CSV reader), `Order/` (cart with undo, order-code parser, `OrderSession`, `OrderHistory`), and `Qr/` (a self-written QR encoder). None of these know about the screen.
- **View:** `Panel/` is a Composite tree. Everything drawn is a `Renderable` with `render(std::ostream&)`, and a `Panel` holds child renderables. Components keep references to model objects and read live state each time they render; nothing pushes updates to them. A shared `Feedback` (message + style) is shown by every page's `CommandBar`.
- **Controller:** `DeliveryApp` owns the model and one root `Panel` per `DeliveryApp::Page` (Restaurants, Menu, Receipt, Help, Qr, History, HistoryDetail, Spin), and renders whichever page is current. `Kiosk` is the read-a-line, update, re-render loop. `Kiosk::handle` dispatches on the current page *before* generic commands: Receipt, Help, Qr, Spin and HistoryDetail act as modal pages. After them come the global `help`/`history`/`show`, then the per-page handlers.

Menus are loaded through an injected `Kiosk::MenuLoader`. Tests construct `DeliveryApp` and `Kiosk` with in-memory restaurants and fake menus, then call `kiosk.handle("...")` and inspect `app.page()`, `kiosk.message()` or the rendered string.

## Conventions that span files

- **80 columns:** every rendered line must fit `ui::kWidth` (80, in `Panel/Component/Terminal.h`). Measure with `text::displayWidth` (CJK counts as 2), never `size()`. `ScreenTest` enforces this in both color modes.
- **Clearing and color:** with `--no-clear --no-color` the output must contain no ESC bytes at all (tested). Only emit `\x1B[2J\x1B[H` when `clearScreen` is true, and in `Kiosk::animateSpin` too.
- **Case:** command words are lowercased in `Kiosk::handle`. Order lines are passed through raw, because notes after `#` keep their case. Item codes (`a1` → `A1`) and order IDs (`101a01`) are case-insensitive.
- **Order code grammar** (`Order/OrderCode`): `A1x2 B1 #note C2*3` means letter+digits, an optional `x`/`*` quantity of 1–99, and a `#` note that belongs to the previous item.
- **Ratings** are stored as integer tenths (0–50). User input `rating 4.5` becomes 45; the owner command `update ID FEE RATING` takes 0–50 directly.
- **Totals:** checkout totals, receipts and history include the restaurant's delivery fee.
- **Default page size** is 5 (`show 1`–`show 8`), applied to the restaurant, menu and history lists.

## QR phone menu

- `MenuQrText` builds the plain-text payload. `QrCode.cpp` handles byte mode, a UTF-8 ECI header when there are non-ASCII bytes, Reed–Solomon parity and block interleaving. `QrMatrix.cpp` handles module placement, the 8 masks and penalty scoring. `QrRender.cpp` draws two module rows per terminal line with half-block characters.
- The code plus its 4-module quiet zone must fit 80 columns. That caps it at version 13: about 425 bytes at error-correction level Low. Restaurant 107 already uses about 332. A menu that is too large throws `std::length_error`, and the kiosk shows an error and stays on the menu.
- In color mode the QR is black on bright white. With `--no-color` the block glyphs are the *light* modules, so it only scans on a dark terminal background. The QR screen is up to about 45 rows tall.
- `QrTest` checks the encoder against ISO/IEC 18004 tables (capacities, format and version words, reference codewords).

## Data files

- `data/restaurants.csv`: `id,name,deliveryFee,rating`.
- `data/menus/<id>.csv`: `code,category,name,price,soldOut,tags`. `soldOut` is yes/no, and tags are separated by `;` (`veg` drives the spinner's vegetarian filter).
- A restaurant without a menu file opens with an empty menu (`getMenuDataOrEmpty`).
- Both files have a header row and are UTF-8 with mixed Chinese and English names.
