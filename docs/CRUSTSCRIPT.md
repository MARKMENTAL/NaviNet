# CRustScript syntax reference

CRustScript is NaviNet's small statically typed, Rust-inspired browser
scripting language (CRS1–CRS5). It is separate from classic JavaScript and is
executed by the page-scoped CRustScript VM in `src/script/`.

See `editors/README.md` for Vim/Neovim syntax highlighting (VSR1).

## Lexical rules

- **Identifiers:** `[A-Za-z_][A-Za-z0-9_]*`; `_` alone is the match wildcard.
  `document` is a reserved browser object name.
- **Comments:** `//` to end of line and non-nested `/* ... */` block comments.
- **Booleans:** `true`, `false`.
- **Integers (`i32`):** decimal literals; unary `-` is an expression (`-10`).
  Integer arithmetic is checked for overflow and division by zero.
- **Floats (`f64`):** decimal literals with optional fraction/exponent
  (`1.5`, `2e3`). Strings are double-quoted; chars are single-quoted.
- **String/char escapes:** `\n`, `\r`, `\t`, `\0`, `\\`, `\"`, `\'`.
- **Unit value:** `()`.
- **Operators:** `||`, `&&`, `==`, `!=`, `<`, `<=`, `>`, `>=`, `+`, `-`, `*`,
  `/`, `%`, unary `!`/`-`, assignment `=`, closures `|...|` / `||`, arrow
  `->`, match arm `=>`, path separator `::`, range `..` and inclusive `..=`.
- **Delimiters:** `( ) [ ] { } , ; :` and method/tuple-field access `.`.
- **Constructors:** `Some(value)`, `None`, `Ok(value)`, `Err(value)`.
- **Macro:** `vec![...]`.

## Types

Built-in types:

| Type | Meaning |
|---|---|
| `bool` | `true` / `false` |
| `i32` | 32-bit signed checked integer |
| `f64` | IEEE double |
| `String` | UTF-8 string |
| `char` | Unicode scalar value |
| `()` | Unit |
| `Element` | DOM element handle |
| `Vec<T>` | Growable reference-semantics vector |
| `[T; N]` | Fixed-length array |
| `(T1, T2, ...)` | Tuple |
| `Map<K, V>` | Reference-semantics map (primitive keys) |
| `Option<T>` | `Some(T)` or `None` |
| `Result<T, E>` | `Ok(T)` or `Err(E)` |
| `Iterator<T>` | Lazy iterator |
| `Rng` | Native random number generator |
| `Range<T>` | `i32` or `f64` range (`..` / `..=`) |
| `fn(T...) -> R` | Function/closure type |

`document` has an internal browser Document handle.

## Declarations and bindings

```rust
let x = 10;              // immutable, inferred
let label: String = "ok";
mut count: i32 = 0;      // mutable (Rust-style let mut is also accepted)
let mut rng = rand::rng();
mut total = 0;           // mutable, inferred
```

- `let mut name` and `mut name` both declare a mutable binding.
- Mutating methods (for example `Vec::push`, `Map::insert`, `Rng::random`)
  require a mutable binding.
- `let` bindings cannot be assigned or passed as mutable receivers.
- Assignment works for variables and index targets: `count = count + 1;`,
  `v[0] = 9;`.

## Functions and closures

```rust
fn add(a: i32, b: i32) -> i32 {
    a + b
}

fn bump(mut x: i32) -> i32 {
    x = x + 1;
    x
}

fn apply(cb: fn(i32) -> i32, x: i32) -> i32 {
    cb(x)
}

let double = |x| x * 2;
let typed: fn(i32) -> i32 = |x: i32| x * 3;
let no_args = || { document.write("hi"); };
```

- Function parameters may be annotated; `mut` parameters mutate their local
  copy/reference.
- Closures infer parameter types where possible; reference cells let closures
  capture mutable locals, including into event and timer callbacks.
- `return expr;` returns early; a final block expression is the result.

## Expressions and statements

- Binary precedence (low to high): `||`, `&&`, equality, ordering, `+ -`,
  `* / %`, unary `! -`, postfix `()` / `[]` / `.field` / `.method()`.
- `if cond { ... } else if ... { ... } else { ... }`
- `while cond { ... }`
- `match scrutinee { pattern => expr, ... }` is exhaustive over supported
  patterns: `_` wildcard, bindings, bool/int/float/string/char literals,
  `Some`/`None`, `Ok`/`Err`, and tuple patterns.
- `v[i]` reads a `Vec`/array element; `v[i] = value` writes it.
- Tuple fields use `.0`, `.1`, etc.
- Ranges: `start..end` (exclusive) and `start..=end` (inclusive); endpoints
  must both be `i32` or both `f64`. Ranges are values of type `Range<T>`.
- Static calls: `Vec::new`, `Map::new`, `rand::rng`.

## Built-in free functions and browser objects

- `str(value)` converts `bool`, `i32`, `f64`, `String`, or `char` to `String`.
- `set_timeout(ms: i32, callback: fn() -> ()) -> i32`
- `set_interval(ms: i32, callback: fn() -> ()) -> i32`
- `clear_timer(id: i32)`
- `document` methods:
  - `write(text: String)`
  - `get_element_by_id(id: String) -> Element`
  - `create_element(tag: String) -> Element`
- Timers are page-scoped, serviced from the ~30 Hz browser tick, capped at 32
  live timers per page and 16 callbacks per tick; timeout delays below zero
  clamp to zero, interval delays clamp to 1 ms, and timers stop on navigation.

### Element methods

`set_text`, `get_text`, `set_attribute`, `get_attribute`,
`remove_attribute`, `set_visible`, `append_child`, `remove_child`, and
`on(event, callback)`.

A `DIV` created with `document.create_element("DIV")` becomes a Motif terminal
window when its `CLASS` attribute contains `terminal`. On a terminal element,
`set_text()`/`get_text()` update/read the title bar text and `append_child()`
adds content blocks to the window body. Existing HTML terminal windows can be
updated the same way via their IDs (and via IDs on child body elements). The
playground's **Custom HTML Windows** sample shows both the HTML markup
(`div.terminal`, `.term-bar`, `.term-title`, `.window-body`) and CRustScript
creation/manipulation. Pressing **Run** submits the script from browser memory
(up to the 64 KB script limit) rather than encoding it into the page URL.

Supported events: `click`, `change`, `submit`, `focus`, `blur`, `mouseover`,
`mouseout`, `load`. Callbacks are synchronous `fn() -> ()` closures.

### Collection methods

- `Vec<T>` / arrays: `len`, `is_empty`, `get`, `push` (Vec), `pop` (Vec),
  `set`, `insert` (Vec), `remove` (Vec), `iter`.
- `Map<K, V>`: `len`, `is_empty`, `insert`, `get`, `contains_key`, `remove`,
  `iter`.
- `Iterator<T>`: `map`, `filter`, `take`, `skip`, `find`, `any`, `all`,
  `count`, `sum`, `collect`, `for_each`.

### Random numbers (`rand`)

```rust
let mut rng = rand::rng();

let n: i32 = rng.random_range(1..=100);   // inclusive
let m: i32 = rng.random_range(0..100);    // exclusive
let f: f64 = rng.random_range(0.0..1.0);  // float range
let u: f64 = rng.random();                // [0.0, 1.0)
let coin: bool = rng.random_bool(0.5);    // probability check
```

- Each `rand::rng()` returns an independent non-cryptographic SplitMix64
  generator seeded from monotonic time, PID and a process counter, so values
  differ between page loads/calls.
- `random_range` rejects empty ranges (`start..start`, `start..=start-1`,
  float ranges with invalid ordering) at runtime.
- `random_bool(p)` requires `0.0 <= p <= 1.0`.
- RNG is for simulation/games; it is not a cryptographic source.

## Limits and deferred features

- Scripts are capped at 64 KB; external `.crs` files are limited to 8 files of
  64 KB each.
- VM limits include a 256-value stack, call depth 64, default 200,000 steps,
  and 512 KB scratch arena per run/callback.
- No JavaScript interoperability, user-defined structs/enums, user generics,
  traits, `for` loops, exceptions, string formatting macros, or async/await.
