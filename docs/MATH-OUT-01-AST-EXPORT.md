# MATH-OUT-01 — AST-preserving math export

**Status:** design, implemented on device (resolver, `numir` writer, USB CDC/MSC);
host-side sync/emitters live in `pcsync` (see MATH-OUT-02).
**Date:** 2026-12-10
**Scope:** expressions only. Matrices are explicitly deferred.
**Delivery (MVP):** USB CDC file handoff, plus the export partition exposed as a
USB Mass Storage LUN. Wi-Fi/Portal export is deferred.
**Supersedes:** the old `MATLAB-*` docs (removed 2026-12-10). MATLAB is now one target,
not the frame.

---

## 0. TL;DR

The calculator is a 2-D structure editor. Its selling point is not that it can print
`2^3^2`; it is that it can preserve **which** `2^3^2` the user typed, through arbitrarily
deep nesting, and make external software behave the same way.

The reliable architecture is:

1. The device AST is the only source of truth.
2. Resolve flat `NodeRow` sequences into a binary tree **on the device**, once.
3. Serialize that tree as a trivial, versioned S-expression (`numir 2`), with literal
   number strings and explicit refusal for unsupported nodes.
4. The host reads the tree with a dumb reader — no precedence parser.
5. Each target emitter wraps every composite node in parentheses. This is the
   `parenthesis: 'all'` trick proven by math.js: the output parse tree is unambiguous
   regardless of the target's precedence and associativity.
6. Validate generated text with the target's own parser/evaluator, not with our code:
   Python `ast`, Formualizer (Excel), GNU Octave (MATLAB), Desmos API (Desmos),
   KaTeX/MathJax (LaTeX).

The only math-specific code we write is the row resolver plus thin emitters. We do not
write a general parser, a precedence table per target, or a structural simplifier.

---

## 1. The problem

### 1.1 What the editor stores

`src/math/MathAST.h` defines a tree, but not a conventional binary expression tree.
The important shapes:

| Node | Shape | Consequence |
|---|---|---|
| `NodeRow` | flat sequence, e.g. `1 + 2 * 3` → `[1, +, 2, *, 3]` | precedence is implicit, applied later |
| `NodeFraction` | numerator slot / denominator slot | grouping is explicit |
| `NodePower` | base slot ^ exponent slot | grouping is explicit |
| `NodeRoot` | radicand slot, optional degree slot | grouping is explicit |
| `NodeParen` | delimited content | explicit grouping, delimiter kind |
| `NodeNumber` | literal text `"6.022"` | must never be converted to `float` |
| `NodeOperator` | binary `+ − × ÷`, plus `±` and relations | unary minus is a leading `Sub` |
| `NodeFunction` | `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `ln`, `log` | argument is a row |
| `NodeLogBase` | `log_n(x)` | base and argument rows |

The cursor capture semantics make the tree richer than a text string:

- `insertPower` captures the node to the left of the cursor into the base. Staying in
  the exponent gives `2^(3^2)`; leaving it first gives `(2^3)^2`.
- `insertFraction` captures the node to the left into the numerator. Staying in the
  denominator gives `1/(2/3)`; leaving first gives `(1/2)/3`.

Both are representable. Export must keep them distinct.

### 1.2 What "same behaviour" means

It means the external expression evaluates the same **tree**, not merely the same
mathematical value. `2^(3^2)` and `(2^3)^2` happen to differ numerically, but the deeper
requirement is structural: a mole-ratio fraction multiplying an atomic mass and
Avogadro's number must keep the numerator/denominator and multiplication grouping the
user built.

Fidelity levels:

| Level | Meaning |
|---|---|
| L0 | a string that looks similar |
| L1 | same mathematical value for one input |
| L2 | same evaluation tree / order of operations |
| L3 | same literal number text, same explicit delimiters, same fraction-vs-linear-division choice |
| L4 | L3 plus a machine-checkable round-trip through the target's parser |

This document targets **L3**, with **L4** as the acceptance gate.

---

## 2. What the device actually does today

### 2.1 Existing serializers are lossy

- `CalculationEngine::serializeForGiac` (`src/math/CalculationEngine.cpp`) emits Giac
  text. It parenthesizes `Fraction` and `Power`, but:
  - flattens `NodeRow` into infix and relies on Giac precedence;
  - drops the delimiters of an explicit `NodeParen` (it emits the content only);
  - rewrites a leading unary `Sub` to `(-1)*`;
  - rejects many node types with a generic "unsupported input element".
- `LatexToAst` (`src/math/LatexToAst.cpp`) proves a subset LaTeX parser is feasible, but
  it is an input path, not a structural exporter.
- `GrapherApp` has a 63-character text serializer; not suitable for export.
- NumIR (`numir1:`) is specified but not implemented; its grammar has drifted from
  `NodeType` (it has `binom`/`lim` with no AST nodes, and misses several current nodes).

### 2.2 Unary minus

`MathEvaluator::evalRow` treats a leading `Sub` operator as negation of **the next
term only** (`src/math/MathEvaluator.cpp:555-569`). It does not negate the whole row.

Therefore:

```text
[Sub, 2, ^, 2]        -> Neg(Power(2,2))  = -4
[Paren([Sub, 2]), ^, 2] -> Power(Paren(Neg(2)),2) = 4
```

The resolver must mirror this exactly. A naive "negate the whole row" would turn
`-2 + 3` into `-(2 + 3)`, which is wrong.

### 2.3 Linear division is a known inconsistency

The `/` key inserts `OpKind::Div`
(`src/apps/CalculationApp.cpp:578`), while the dedicated fraction key calls
`insertFraction`. The ENTER pipeline serializes `Div` to `/` and lets Giac evaluate it,
so the displayed result is usually right.

But `MathEvaluator::evalWithPrecedence` only processes `OpKind::Mul`; `Div` falls into
the `else` branch and is treated as subtraction
(`src/math/MathEvaluator.cpp:628-647`). That makes `MathEvaluator` an invalid oracle for
export tests. Either fix it to handle `Div` at multiplicative precedence, or exclude it
from the export validation path and use Giac/device results as truth.

### 2.4 Literal numbers

`NodeNumber` stores a string. `evalNumber` can parse it, and the Giac serializer
validates digits/dots. Export must preserve the string and only apply syntax-safe
normalization (for example `.5` → `0.5`), never a float conversion.

---

## 3. Research: existing implementations

Research snapshot: 2026-12-10. The short version is that **no single library does this
whole job**, but every necessary piece is proven somewhere.

### 3.1 MathJSON / Cortex Compute Engine

- Spec: <https://cortexjs.io/math-json> (moved to <https://epsil.dev/math-json/>)
- Engine: <https://github.com/cortex-js/compute-engine>
- License: MIT.

What it proves:

- A JSON tree of named operators is a viable interchange format.
- Non-canonical structure is a first-class mode:
  `ce.parse(latex, { form: 'raw' })` and `{ form: 'structural' }`.
- `toMathJson()` / `.latex` / `.toLatex()` serialize; `isSame()` compares structure.
- Exact number text can be preserved as `{"num":"3.14159..."}`.

Documented examples:

```js
ce.parse("\\frac{7}{-4}").json
// ["Rational", -7, 4]

ce.parse("\\frac{7}{-4}", { form: 'raw' }).json
// ["Divide", 7, -4]
```

Caveats:

- Canonicalization is the default. `.json` also applies "sugaring" (`Power` → `Square`);
  use `toMathJson()` for serialization.
- It emits MathJSON and LaTeX only. It does **not** emit Python/MATLAB/Excel.
- It is JavaScript/TypeScript; adding it to the host adds a runtime dependency.

Verdict: the best reference for a structural IR and the best optional host tool for
LaTeX parsing/serialization. Not the codegen path.

### 3.2 math.js

- Docs: <https://mathjs.org/docs/expressions/customization.html>
- Expression trees: <https://mathjs.org/docs/expressions/expression_trees.html>
- License: Apache-2.0.

What it proves:

- A printer can preserve explicit `ParenthesisNode`s and an `implicit` multiplication
  flag.
- `toString({ parenthesis: 'all' })` prints every grouping in the node tree, making the
  output precedence-unambiguous. This is exactly the policy this design adopts.

```js
math.parse('3+4*2').toString({ parenthesis: 'all' })
// "3 + (4 * 2)"
```

Caveats: no MATLAB/Excel/Python emitters. It is a printer architecture reference.

### 3.3 Plurimath

- <https://github.com/plurimath/plurimath>
- Common data model over MathML 3/4, AsciiMath, UnicodeMath, OpenMath 2/3,
  Content MathML, LaTeX, and OMML. It converts among them and has an evaluator.
- It documents a "supported semantic surface and typed refusals" for OpenMath — the same
  fail-closed posture this design uses.

Caveats: presentation/standards formats, not code targets. License needs verification
(the conventional `LICENSE` path returned 404 at research time).

Verdict: strong reference for a unified model and typed refusals; optional LaTeX/OMML
validator; not the core.

### 3.4 Standards

| Standard | What it is | Why not the internal IR |
|---|---|---|
| Content MathML | W3C semantic expression tree | XML-heavy; large vocabulary; overkill for firmware |
| OpenMath | Semantic tree + content dictionaries | Same, plus CD resolution |
| OMML | Office Math Markup for Word | Word equations, not Excel formulas |
| UnicodeMath | Microsoft linear math format | Presentation/linearization, still not code |
| LaTeX | Typesetting language | Ambiguous/lossy as an IR; needs a full TeX parser |

These are useful as optional export targets (especially LaTeX/OMML), not as the wire
format between device and host.

### 3.5 Commercial prior art

Maple's `CodeGeneration` package translates expressions to C, C#, Fortran, Java,
JavaScript, Julia, MATLAB, Perl, Python, R, Swift, and Visual Basic. Its
`Printer:-GetPrecedence` / `SetPrecedence` API is the canonical per-target
precedence-table approach:

- <https://www.maplesoft.com/support/help/maple/view.aspx?path=CodeGeneration%2FPython>
- <https://www.maplesoft.com/support/help/maple/view.aspx?path=CodeGeneration%2FMatlab>
- <https://www.maplesoft.com/support/help/maple/view.aspx?path=CodeGeneration%2FLanguageDefinition%2FPrinter%2FGetPrecedence>

This proves the problem is solved, and also shows the complexity we can avoid: instead of
maintaining a precedence table per language, emit maximal parentheses.

### 3.6 SymPy is not the fidelity path

SymPy has code printers, but it canonicalizes and evaluates eagerly. Two concrete
findings:

1. Open printer audit: <https://github.com/sympy/sympy/issues/30844> — "systematic review
   of precedence and other defects across LaTeX, pretty, str/srepr, MathML and code
   printers (~230 findings)." Still open. See also
   <https://github.com/sympy/sympy/issues/16882> (inconsistent fraction codegen).
2. Local SymPy 1.14 check:

   ```python
   from sympy import Pow, Integer
   Pow(2, Pow(3, 2), evaluate=False)
   # srepr -> Pow(Integer(2), Integer(9))
   ```

   The inner power evaluated anyway. `evaluate=False` is not a structural guarantee;
   `Add`/`Mul` also flatten and sort.

Verdict: SymPy may be an optional compute engine or a cross-check. It must not construct,
round-trip, or serialize the user's expression.

Giac has the same problem: it is the device's compute engine, and it canonicalizes.
`serializeForGiac` is an evaluation adapter, not a fidelity emitter.

### 3.7 Target parsers and oracles

| Target | Parser / validator | Evaluator oracle | Notes |
|---|---|---|---|
| Python | stdlib `ast.parse` + `ast.dump` | `eval` / `compile` | Zero dependencies; authoritative. |
| MATLAB | `tree-sitter-matlab` | GNU Octave headless | Octave was not installed on the research machine; CI needs `octave` or a container. |
| Excel | `formualizer-parse` (Rust) | Formualizer workbook | Pratt parser, stable AST, `canonical_formula`, `is_parenthesized()` on `BinaryOp`/`Function`, evaluator, 400+ builtins. MIT/Apache-2.0. |
| Desmos | none public | Desmos JS API | `setExpression({latex})`, `HelperExpression({latex})`, `observe('numericValue')`, `expressionAnalysis` (`isError`, `evaluation.value`). Needs API key + browser. |
| LaTeX | KaTeX / MathJax | rendering only | Use to confirm syntax, not semantics. |

Links:

- Formualizer parser: <https://docs.rs/formualizer/latest/formualizer/struct.Parser.html>
- Formualizer AST: <https://docs.rs/formualizer/latest/formualizer/struct.ASTNode.html>
- Desmos API: <https://www.desmos.com/api/v1.13/docs/index.html>
- Octave CLI: <https://docs.octave.org/latest/Command-Line-Options.html>
- tree-sitter-matlab: <https://github.com/acristoffers/tree-sitter-matlab>

---

## 4. Decisions

### D1 — Device AST is the source of truth

No host-side parser is allowed to redefine precedence. The host receives a tree.

### D2 — Structural S-expression wire format (`numir 2`)

Not flat infix. Not LaTeX. JSON is optional, not required.

Why S-expression:

- Compact for USB/Wi-Fi.
- A host reader is small and has no precedence logic.
- Direct 1:1 mapping to `NodeType`.
- Easy to audit and fuzz.

Why not MathJSON as the core:

- It would add a JavaScript dependency and a mapping layer.
- Its default mode canonicalizes; raw mode is better but still has its own operator
  vocabulary and "sugaring".
- A MathJSON projection can be added later mechanically if tooling compatibility is
  wanted.

### D3 — Resolve rows to binary trees on the device

`NodeRow` is flat. The device resolves it once, using the same semantics as the
evaluator, and emits only binary nodes. The host never sees `[1, +, 2, *, 3]`.

If the host resolved rows, precedence would be duplicated and could drift from the
device. One definition, one place.

### D4 — Maximal parentheses on emit

Every composite node is parenthesized. This makes the emitted string's parse tree equal
to the IR by construction, independent of target precedence and associativity.

This is the math.js `parenthesis: 'all'` behaviour.

Costs:

- More characters.
- Slightly less pretty output.
- Excel formula length grows; cap depth/length and refuse beyond a limit.

Benefits:

- No per-target precedence table.
- No associativity assumptions.
- No implicit-multiplication ambiguity.
- Errors reduce to syntax errors or leaf-semantics errors, both caught by the target's
  parser/evaluator.

A future "pretty" mode may minimize parentheses with a proven printer. It is not the
default and not v1.

### D5 — Fail closed

If any node, operator, delimiter, or target mapping is unsupported, emit nothing and
return a typed error. Never emit a partially correct expression.

### D6 — SymPy/Giac are not structural tools

SymPy and Giac may compute. They may not construct or round-trip the export tree.

### D7 — Matrices are deferred

`NodeMatrix` capacity is 6 and `MatrixEngine::MAX_DIM` is 5. Matrices need their own
semantics decisions:

- `*` vs `.*` vs `@` in MATLAB;
- `MMULT` vs array arithmetic in Excel;
- list/matrix syntax in Desmos;
- indexing base and shape.

Do not guess. Expressions first.

### D8 — MVP delivery is USB CDC + USB MSC

The export MVP writes a file to the dedicated `spiffs` data partition and is
pulled over USB CDC with `tools/usb_sync.py sync` (and the `numos-sync` host).
The same partition is a **FATFS** volume exposed as a USB Mass Storage LUN, so a
host may instead mount the drive and copy `/export/e<seq>.numir` directly; CDC
remains the deterministic, checksummed path.

The partition was converted from LittleFS to FATFS (wear-levelling preserved) so
the host can mount it. `src/hal/DeviceFs.*` presents the historical Arduino
`LittleFS`/`File` API over `esp_vfs_fat`; USB MSC reads and writes through the
same wear-levelling layer, never the raw partition.

The exporter exposes one transport-agnostic seam, `writeExportFile(path, bytes)`.
Portal/Wi-Fi can call the same seam later, after Portal token authentication exists
(see Risk 7). Until then, do not promote Portal file access as part of export.

Acceptance for this seam: a `numir 2` document written to the FAT volume can be
listed and retrieved byte-for-byte with `usb_sync.py ls` / `get`, and is visible
to a host that mounts the MSC drive.

---

## 5. Wire format: `numir 2`

### 5.1 Grammar

```text
document := "(" "numir" version expr ")"
version  := integer
expr     :=
    "(" "num" string ")"
  | "(" "var" string ")"
  | "(" "const" ("pi" | "e" | "i") ")"
  | "(" "add" expr expr ")"
  | "(" "sub" expr expr ")"
  | "(" "mul" expr expr ")"
  | "(" "div" expr expr ")"
  | "(" "neg" expr ")"
  | "(" "frac" expr expr ")"
  | "(" "pow" expr expr ")"
  | "(" "root" expr ")"
  | "(" "root" expr expr ")"
  | "(" "paren" expr ")"
  | "(" "abs" expr ")"
  | "(" "sin" expr ")"
  | "(" "cos" expr ")"
  | "(" "tan" expr ")"
  | "(" "asin" expr ")"
  | "(" "acos" expr ")"
  | "(" "atan" expr ")"
  | "(" "ln" expr ")"
  | "(" "log10" expr ")"
  | "(" "logb" expr expr ")"      ; argument, base
```

Notes:

- All compound nodes are **binary** (or unary). There is no n-ary `mul`/`add`, because
  n-ary nodes invite reassociation.
- `frac` is the stacked fraction; `div` is linear division. Both are preserved because
  the user typed one or the other.
- `paren` preserves an explicit `NodeParen` with `DelimKind::Paren`.
- `abs` covers `NodeParen` with `DelimKind::Bar`.
- `root` with one operand is a square root; with two, the second is the degree.
- Numbers are strings, never JSON floats.
- Symbols and function names are strings, which keeps the reader simple and extendable.

### 5.2 Example

A mole-ratio-style expression:

```lisp
(numir 2
  (mul
    (mul
      (num "6.022")
      (pow (num "10") (num "23")))
    (frac (num "1") (num "12.011"))))
```

A nested power that must not be reassociated:

```lisp
(numir 2
  (pow (num "2") (pow (num "3") (num "2"))))
```

versus

```lisp
(numir 2
  (pow (pow (num "2") (num "3")) (num "2")))
```

### 5.3 v1 node allowlist

Supported:

```text
num  var  const(pi|e|i)
add  sub  mul  div  neg
frac  pow  root  paren  abs
sin  cos  tan  asin  acos  atan
ln  log10  logb
```

Explicitly refused in v1:

```text
Empty
Operator(PlusMinus)
relations (= < > <= >= !=)
Matrix
PeriodicDecimal
Summation
DefIntegral
Subscript
BigOp
Interval
Piecewise
Call
Unevaluated
Collection
SpecialValue
Equation
Bracket / Brace delimiters
```

Refusal codes:

| Code | Meaning |
|---|---|
| `E_EMPTY` | empty or effectively empty row |
| `E_INCOMPLETE` | `NodeEmpty` encountered |
| `E_UNSUPPORTED_NODE` | node type not in the allowlist |
| `E_UNSUPPORTED_DELIM` | non-paren, non-bar delimiter |
| `E_UNSUPPORTED_OPERATOR` | operator not in `+ - * /` |
| `E_DEPTH` | tree exceeds the configured max depth |
| `E_TARGET_UNSUPPORTED` | target cannot represent a supported node (e.g. `i` in Excel) |
| `E_TARGET_DOMAIN` | target semantics are not defined for this node (e.g. even root of a negative number) |

Every refusal includes the node type and a path (`root.0.1...`) so the UI can say what
failed.

### 5.4 Versioning

- The prefix is `(numir N ...)`.
- The reader rejects unknown versions with `E_VERSION`.
- Adding a node type increments the version; changing the meaning of an existing node
  increments it too.
- A v2 reader must reject v3 documents rather than guess.

---

## 6. Row resolver

### 6.1 Algorithm

Mirror `MathEvaluator::evalRow` and the device's Giac behaviour.

```text
resolveExpr(node):
  switch node.type:
    Row        -> resolveRow(node)
    Number     -> Num(node.value)
    Fraction   -> Frac(resolveExpr(node.numerator), resolveExpr(node.denominator))
    Power      -> Pow(resolveExpr(node.base), resolveExpr(node.exponent))
    Root       -> Root(resolveExpr(node.radicand), node.hasDegree ? resolveExpr(node.degree) : none)
    Paren      -> Paren(resolveExpr(node.content))
    Function   -> Call(node.funcKind, resolveExpr(node.argument))
    LogBase    -> LogBase(resolveExpr(node.argument), resolveExpr(node.base))
    Constant   -> Const(node.constKind)
    Variable   -> Var(node.name)
    Empty      -> error E_INCOMPLETE
    default    -> error E_UNSUPPORTED_NODE

resolveRow(row):
  kids = row.children
  if kids empty: error E_EMPTY

  i = 0
  if kids[0] is Operator(Sub):
      i = 1
      if i >= n: error E_INCOMPLETE
      terms = [ Neg(resolveExpr(kids[i])) ]
      i += 1
  else if kids[0] is Operator(Add):
      i = 1
      if i >= n: error E_INCOMPLETE
      terms = [ resolveExpr(kids[i]) ]
      i += 1
  else if kids[0] is Operator:
      error E_UNSUPPORTED_OPERATOR   // leading * or / is invalid
  else:
      terms = [ resolveExpr(kids[0]) ]
      i = 1

  ops = []
  while i < n:
      if kids[i] is Operator:
          op = kids[i].op
          if op not in {Add, Sub, Mul, Div}: error E_UNSUPPORTED_OPERATOR
          ops.append(op)
          i += 1
          if i >= n: error E_INCOMPLETE
          terms.append(resolveExpr(kids[i]))
          i += 1
      else:
          // juxtaposition = implicit multiplication
          ops.append(Mul)
          terms.append(resolveExpr(kids[i]))
          i += 1

  return foldPrecedence(terms, ops)
```

`foldPrecedence`:

1. Fold `Mul` and `Div` left-to-right into multiplicative terms.
2. Fold `Add` and `Sub` left-to-right into the final tree.

This matches standard precedence and Giac's left-associative `/` and `*`.

**Important:** `MathEvaluator` currently mishandles `Div` (see §2.3). Fix it or do not use
it as the oracle. The resolver follows the intended/Giac semantics: `Div` is
multiplicative and left-associative.

### 6.2 Resolver examples

Input row `[Sub, 2, Add, 3]`:

```lisp
(add (neg (num "2")) (num "3"))
```

not `(neg (add (num "2") (num "3")))`.

Input row `[1, Div, 2, Mul, 3]`:

```lisp
(mul (div (num "1") (num "2")) (num "3"))
```

Input row `[1, Div, 2, Mul, 3]` is `(1/2)*3`, not `1/(2*3)`. To get the latter, the user
must build a `NodeFraction` with a denominator row `[2, Mul, 3]`, which resolves to
`(frac (num "1") (mul (num "2") (num "3")))`.

Input `[2, Mul, Paren([3, Add, 4])]`:

```lisp
(mul (num "2") (paren (add (num "3") (num "4"))))
```

Input `[2, Mul, 3, Mul, 4]`:

```lisp
(mul (mul (num "2") (num "3")) (num "4"))
```

### 6.3 Depth and size limits

Reuse `enginecontract::kMaxTreeDepth` where possible. Add a serialized-size cap for
targets with formula-length limits (notably Excel's 8192-character limit). Refuse with
`E_DEPTH` / `E_SIZE`, never truncate.

---

## 7. Target emitters

### 7.1 Common rules

- Every composite node is wrapped in parentheses.
- Multiplication is always explicit: `*`, `\cdot`. Never rely on juxtaposition.
- Numbers are emitted from their literal text. Apply only:
  - `.5` → `0.5`
  - `3.` → `3.0`
  - reject anything that is not digits plus at most one dot.
- Unary negation emits `(-(x))`, never a bare `-x` adjacent to a power.
- Functions always get explicit parentheses: `sin((x))`, `\sin\left(x\right)`.
- A leading `Sub` becomes `neg`; a binary `Sub` becomes `sub`.
- If a leaf cannot be represented, refuse the whole expression.

### 7.2 Operator mapping

| IR | Python (`math`) | Python (`numpy`) | MATLAB/Octave | Excel | Desmos/LaTeX |
|---|---|---|---|---|---|
| `add` | `((a)+(b))` | `((a)+(b))` | `((a)+(b))` | `((a)+(b))` | `\left((a)+(b)\right)` |
| `sub` | `((a)-(b))` | `((a)-(b))` | `((a)-(b))` | `((a)-(b))` | `\left((a)-(b)\right)` |
| `mul` | `((a)*(b))` | `((a)*(b))` | `((a)*(b))` | `((a)*(b))` | `\left(a\right)\cdot\left(b\right)` |
| `div` | `((a)/(b))` | `((a)/(b))` | `((a)/(b))` | `((a)/(b))` | `\frac{a}{b}` |
| `frac` | `((a)/(b))` | `((a)/(b))` | `((a)/(b))` | `((a)/(b))` | `\frac{a}{b}` |
| `pow` | `((a)**(b))` | `((a)**(b))` | `((a)^(b))` | `((a)^(b))` | `\left(a\right)^{\left(b\right)}` |
| `neg` | `(-(a))` | `(-(a))` | `(-(a))` | `(-(a))` | `-\left(a\right)` |
| `abs` | `abs(a)` | `np.abs(a)` | `abs(a)` | `ABS(a)` | `\left|a\right|` |

`div` and `frac` collapse to the same code in every code target. In LaTeX they can stay
distinct: `\frac` for the stacked fraction, `a/b` (parenthesized) for linear division.
Desmos renders division as a fraction anyway; document that limitation.

### 7.3 Functions and constants

| IR | Python (`math`) | Python (`numpy`) | MATLAB/Octave | Excel | Desmos/LaTeX |
|---|---|---|---|---|---|
| `sin` | `math.sin(a)` | `np.sin(a)` | `sin(a)` | `SIN(a)` | `\sin\left(a\right)` |
| `cos` | `math.cos(a)` | `np.cos(a)` | `cos(a)` | `COS(a)` | `\cos\left(a\right)` |
| `tan` | `math.tan(a)` | `np.tan(a)` | `tan(a)` | `TAN(a)` | `\tan\left(a\right)` |
| `asin` | `math.asin(a)` | `np.arcsin(a)` | `asin(a)` | `ASIN(a)` | `\arcsin\left(a\right)` |
| `acos` | `math.acos(a)` | `np.arccos(a)` | `acos(a)` | `ACOS(a)` | `\arccos\left(a\right)` |
| `atan` | `math.atan(a)` | `np.arctan(a)` | `atan(a)` | `ATAN(a)` | `\arctan\left(a\right)` |
| `ln` | `math.log(a)` | `np.log(a)` | `log(a)` | `LN(a)` | `\ln\left(a\right)` |
| `log10` | `math.log10(a)` | `np.log10(a)` | `log10(a)` | `LOG10(a)` | `\log\left(a\right)` |
| `logb(a,b)` | `math.log(a, b)` | `np.log(a)/np.log(b)` | `log(a)/log(b)` | `LOG(a, b)` | `\log_{b}\left(a\right)` |
| `root(a)` | `math.sqrt(a)` | `np.sqrt(a)` | `sqrt(a)` | `SQRT(a)` | `\sqrt{a}` |
| `root(a,n)` | domain-aware `a**(1/n)` | domain-aware | `nthroot(a, n)` | `a^(1/n)` | `\sqrt[n]{a}` |
| `pi` | `math.pi` | `np.pi` | `pi` | `PI()` | `\pi` |
| `e` | `math.e` | `np.e` | `exp(1)` | `EXP(1)` | `e` |
| `i` | `1j` | `1j` | `1i` | refuse | `i` |

### 7.4 Target-specific caveats

**Python**

- `math` and `numpy` profiles are different. `math.log(a, b)` accepts a base; NumPy's
  `np.log` does not, so use `np.log(a)/np.log(b)`.
- `math.sqrt` is real-only. For a general `root(a, n)`, use a domain-aware helper or
  refuse when the target cannot express it.
- Integer division is not used; all division is true division in Python 3.

**MATLAB/Octave**

- `^` is left-associative; maximal parentheses make that irrelevant.
- `log` is natural log; `log10` is base 10; `log2` is base 2.
- `nthroot(a, n)` is the real nth root, which matches the calculator's radical better
  than `a^(1/n)` for negative radicands and odd `n`.
- `exp(1)` avoids relying on a variable named `e`.
- `1i` is the imaginary unit.
- Element-wise operators (`.*`, `./`, `.^`) are a matrix-version concern; expressions
  use scalar `*`, `/`, `^`.

**Excel**

- Every formula begins with `=`.
- Argument separator is `,` in the en-US formula dialect. Locale-dependent separators
  are a host/UI concern; do not silently switch.
- `^` is left-associative and unary minus binds tighter: `-2^2 = 4`. Maximal
  parentheses emit `=(-(2^2))`, which is `-4`.
- `PI()` and `EXP(1)` are function calls.
- There is no native imaginary unit. Refuse `i` for Excel in v1.
- Excel has an 8192-character formula limit. Refuse with `E_SIZE` before emitting.

**Desmos / LaTeX**

- Use `\left(...\right)` for grouping, `\frac{}{}`, `\cdot`, `\sqrt[n]{}`.
- Desmos supports `\sin`, `\cos`, `\tan`, `\arcsin`, `\arccos`, `\arctan`, `\ln`,
  `\log`, `\log_{b}`, `\pi`, `e`, `i`.
- Desmos has no public offline parser. Validate with the JS API, not with our own TeX
  parser.
- LaTeX is presentation-only. Generate it from the tree; never parse it back as the
  source of truth.

### 7.5 Roots and domains

`root(a, n)` is the one leaf with a real semantic fork:

- MATLAB `nthroot` gives the real root for negative `a` and odd `n`.
- Python `a**(1/n)` can return a complex value or a domain error.
- Excel `a^(1/n)` follows its own numeric rules.
- Desmos `\sqrt[n]{a}` follows Desmos's real/complex rules.

v1 should either:

1. restrict `root` to non-negative radicands, or
2. emit a target-specific real-root formula with sign handling, or
3. refuse when the domain is not statically safe.

Pick one and test it. Do not hand-wave.

---

## 8. Validation plan

### 8.1 Golden corpus

Each case stores:

- an AST/S-expression;
- the device result (via Giac);
- expected per-target text or, preferably, only parse/eval assertions;
- notes on the target-specific semantics.

Minimum corpus:

```text
2^(3^2)          vs (2^3)^2
1/(2/3)          vs (1/2)/3
-(2^2)           vs (-2)^2
2/3/4            vs 2/(3/4)
2(3+4)           vs (2+3)(4+5)
sin(x)^2         vs sin(x^2)
sin(2x)          vs sin(2)*x
2^-3             vs -2+3
6.022*10^23
(2.5)*(1/12.011)*(6.022*10^23)
log_2(8), ln(e), sqrt(2), root(3,-8)
1/2x
```

The `1/2x` case is deliberately included: linear `/` plus implicit multiplication must
resolve as `(1/2)*x` in the row model; a stacked fraction with denominator `2x` must
resolve as `1/(2*x)`. Both are valid, and they are different.

### 8.2 Three checks per case

1. **Device truth**
   Build the AST, evaluate through Giac, record the result.
2. **Target parse**
   Python `ast.parse`; Formualizer `Parser`; `tree-sitter-matlab`; Desmos API;
   KaTeX/MathJax. Assert no syntax error. Where the parser exposes structure, assert the
   re-parsed tree is isomorphic to the IR (modulo target-required wrappers).
3. **Target eval**
   Python `eval`; Formualizer workbook; Octave; Desmos `HelperExpression`. Compare
   numerically with tolerance.

### 8.3 Property tests

- Generate random ASTs from the supported node set, including deep nesting.
- Resolve to `numir 2`.
- Write, read back, and compare trees.
- Emit each target; parse; evaluate with random bindings; compare within tolerance.
- Include malformed inputs: missing operands, unknown nodes, wrong arity, deep nesting,
  oversized output, invalid number text.
- Assert: no crash, no partial output, typed error.

### 8.4 Acceptance gate

- Every corpus case parses in every target.
- Every emitted expression is structurally isomorphic to the device tree.
- Every numeric result matches the device within documented tolerance.
- Every unsupported construct produces a typed refusal.
- No case emits text that the target parser rejects.
- No case uses implicit multiplication or a bare unary minus next to a power.

### 8.5 CI

- Python: built-in, no dependency.
- Excel: Formualizer (Rust) in CI, or LibreOffice headless as a fallback.
- MATLAB: GNU Octave container; `tree-sitter-matlab` for parse-only checks.
- Desmos: nightly/manual Playwright job with an API key.
- LaTeX: KaTeX/MathJax parse check.

---

## 9. Tradeoffs

### 9.1 S-expression vs MathJSON

| | S-expression (`numir 2`) | MathJSON |
|---|---|---|
| Host parser | ~100 lines, no deps | JSON parser + engine |
| Device output | compact, easy to write | more verbose |
| Exact number text | native string | supported via `{"num":"..."}` |
| Tooling | custom | Compute Engine, LaTeX parse/serialize, `isSame` |
| Canonicalization risk | none, we own the format | raw/structural mode required |
| Codegen | still custom | still custom |

**Decision:** S-expression core. Add a MathJSON projection later only if tooling
compatibility is worth the mapping layer.

### 9.2 Maximal vs minimal parentheses

| | Maximal | Minimal |
|---|---|---|
| Correctness proof | parse tree equals IR by construction | requires per-target precedence table |
| Output size | larger | smaller |
| Readability | noisier | prettier |
| Bug surface | syntax/leaf mapping only | precedence, associativity, unary minus |
| Precedent | math.js `parenthesis: 'all'` | Maple `SetPrecedence` |

**Decision:** maximal by default. Optional pretty mode later.

### 9.3 Device resolver vs host resolver

| | Device | Host |
|---|---|---|
| Precedence defined | once, next to the AST | duplicated |
| Firmware cost | small code/flash | zero |
| Drift risk | low | high |
| Debuggability | host tests can replay | host can change without device |

**Decision:** device resolver; host reader is dumb.

### 9.4 Custom emitters vs a library

| | Custom thin emitters | Adopt a library |
|---|---|---|
| Targets | exactly the ones we need | whatever the library supports |
| Fidelity | full control, maximal parentheses | canonicalization and printer bugs |
| Dependencies | none | JS/Ruby/Rust/Python runtime |
| Work | ~200 lines per target + tests | integration + workarounds |

**Decision:** custom emitters, with third-party parsers/evaluators as validators.

### 9.5 Exact vs float

The device uses exact arithmetic. Python/MATLAB/Excel/Desmos use floating point. Export
can preserve **structure** exactly but not necessarily **numeric bits**. Document a
tolerance and test with it. Do not claim bit-identical results.

### 9.6 LaTeX as IR vs target

LaTeX is presentation syntax: `\frac`, `^`, `\left`, implicit multiplication, and
spacing do not encode a unique tree. Parsing it requires a full TeX parser, and
round-tripping is lossy. Use LaTeX only as a generated leaf target.

### 9.7 Full AST vs v1 subset

A fail-closed subset ships sooner and is testable. Add nodes only with an explicit
mapping and corpus coverage. Do not emit "best effort" for unsupported nodes.

### 9.8 Matrices now vs later

Matrices multiply the semantic decisions (`*` vs `.*`, `MMULT`, shape, indexing).
Defer them. Expressions are the core selling point and are already hard enough to get
right.

---

## 10. Risks and open questions

1. **`OpKind::Div` in `MathEvaluator`.** It is treated as subtraction. Fix it or exclude
   `MathEvaluator` from the oracle path. This is a pre-existing bug, not caused by
   export.
2. **`NodeParen` delimiters.** `Bracket` and `Brace` may mean grouping or collection.
   v1 refuses them until their semantics are pinned down.
3. **`root` domain.** Negative radicands and even/odd degrees differ across targets.
   Decide restrict/emit/refuse per target.
4. **Excel locale.** Commas vs semicolons and decimal separators. Assume the en-US
   formula dialect and document it.
5. **Desmos API.** Needs a key, a browser, and network; not suitable for every CI run.
6. **MATLAB vs Octave.** Octave is close but not identical. Treat Octave as a strong
   oracle, not a guarantee.
7. **Portal authentication.** `src/net/Portal.cpp` exposes file get/write/delete with no
   auth. Exporting files makes a token a prerequisite before promotion.
8. **Doc staleness.** This document will age. The durable artifacts are the corpus,
   the `numir 2` grammar, and the host tests.

---

## 11. Implementation sequence

1. **Freeze the device oracle.** Decide/fix `Div`; confirm `-2^2`, `2^3^2`, `1/2/3`,
   and implicit multiplication against Giac.
2. **Implement the resolver** on the device, with host unit tests for every row shape.
3. **Implement `numir 2` writer + host reader**, plus round-trip and malformed-input
   tests.
4. **Python emitter** (`math` and `numpy` profiles) + `ast` validator.
5. **MATLAB/Octave emitter** + Octave evaluator tests.
6. **Excel emitter** + Formualizer parse/eval tests.
7. **Desmos/LaTeX emitter** + KaTeX parse check + Desmos API nightly test.
8. **Property tests** and CI wiring.
9. **Only then** revisit transport/add-on packaging. The MVP handoff is USB CDC
   plus a FATFS volume exposed over USB MSC: write to the `spiffs` partition, pull
   with `tools/usb_sync.py sync`, or mount the drive. Wi-Fi/Portal export waits for
   Portal token auth and pairing. MATLAB becomes one client of the export pipeline, not
   the pipeline.

---

## 12. References

- MathJSON: <https://cortexjs.io/math-json>
- Compute Engine: <https://github.com/cortex-js/compute-engine>
- Compute Engine LaTeX guide: <https://epsil.dev/compute-engine/guides/latex-syntax/>
- Compute Engine canonical forms: <https://epsil.dev/compute-engine/guides/canonical-form/>
- math.js customization (parentheses): <https://mathjs.org/docs/expressions/customization.html>
- math.js expression trees: <https://mathjs.org/docs/expressions/expression_trees.html>
- Plurimath: <https://github.com/plurimath/plurimath>
- Formualizer parser: <https://docs.rs/formualizer/latest/formualizer/struct.Parser.html>
- Formualizer AST: <https://docs.rs/formualizer/latest/formualizer/struct.ASTNode.html>
- Desmos API: <https://www.desmos.com/api/v1.13/docs/index.html>
- GNU Octave CLI: <https://docs.octave.org/latest/Command-Line-Options.html>
- tree-sitter-matlab: <https://github.com/acristoffers/tree-sitter-matlab>
- SymPy printer audit: <https://github.com/sympy/sympy/issues/30844>
- SymPy fraction codegen issue: <https://github.com/sympy/sympy/issues/16882>
- Maple CodeGeneration Python: <https://www.maplesoft.com/support/help/maple/view.aspx?path=CodeGeneration%2FPython>
- Maple CodeGeneration MATLAB: <https://www.maplesoft.com/support/help/maple/view.aspx?path=CodeGeneration%2FMatlab>
- Maple precedence API: <https://www.maplesoft.com/support/help/maple/view.aspx?path=CodeGeneration%2FLanguageDefinition%2FPrinter%2FGetPrecedence>
- OpenMath: <https://www.openmath.org/>
- Content MathML: <https://www.w3.org/TR/MathML3/>
- UnicodeMath: <https://www.unicode.org/notes/tn28/UTN28-PlainTextMath-v3.2.pdf>
