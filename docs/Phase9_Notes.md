# Phase 9 - Development Log (Notes)

## Objective
Add a RAG + tool-calling "Chess Coach" on top of the C Chess Engine (CCE). A Python layer lets an LLM explain chess positions using (a) retrieved opening theory (RAG) and (b) the engine's own analysis (a UCI subprocess tool call). The engine's search, evaluation and move generation logic are not modified.

## What Is To Be Done In This Phase
1. **Headless engine build:** a UCI-only executable (`chess_uci.exe`) with no Raylib dependency, so Python can launch it as a subprocess. Patch `uci.c` where needed (`go movetime`, root hash key).
2. **Engine tool (Python):** `engine_tool.py` wraps the engine over UCI (stdin/stdout, timeouts, error handling, mate-score parsing) and is covered by tests.
3. **RAG pipeline:** download opening and theory data, then ingest (chunk, embed, store in Chroma), retrieve (vector search) and build cited prompts.
4. **Evaluation harness:** a question set and a script measuring retrieval, faithfulness and latency, plus an LLM-only baseline to compare against.
5. **Hybrid retrieval:** BM25 combined with vector search, plus metadata filters (opening, ECO code), re-evaluated against the baseline.
6. **Coach agent:** an LLM tool-calling loop with `analyze_position` (engine) and `search_theory` (RAG), plus a faithfulness check of LLM claims against engine output.
7. **App and docs:** a minimal Streamlit UI, an auto-generated `results.md`, and README and architecture docs.

## Planned Steps
- 9.1 Headless UCI build (`main_uci.c`, `make uci`, `uci.c` patches)
- 9.2 Engine tool wrapper (`engine_tool.py`) + tests
- 9.3 Basic RAG pipeline (ingest, retrieve, prompt)
- 9.4 Evaluation harness + LLM-only baseline
- 9.5 Hybrid retrieval (BM25 + vector) + metadata filters
- 9.6 Tool-calling coach agent + faithfulness check
- 9.7 Streamlit app, results table, README and docs

## Constraints
- Do not modify search, evaluation or move generation logic.
- Existing `make` (Raylib GUI, `game.exe`) must keep working.
- API keys live in `.env` and are never committed.
- Ask before adding heavy dependencies beyond the planned list.

## Starting Point
- Branch: `phase9-rag-coach`, created from a clean `main`.
- Engine builds to `game.exe` (Raylib GUI). The `uci` argument runs a headless UCI mode.
- Pre-checks done:
  - No engine file defines `main` or depends on Raylib or `ui/`.
  - `uci.c` already handles `uci`, `isready`, `ucinewgame`, `position` and `go depth`, and flushes stdout after each command.
  - `uci.c` is missing `go movetime`, and `position` leaves the root `hashKey` unset (found by reading `fen.c` and `uci.c`).
  - `search.c` prints `==== ITERATIVE DEEPENING ====` banner lines to stdout, so the Python parser must ignore anything that isn't `info` or `bestmove`.
  - Python 3.13.2 and pip are installed; the terminal is PowerShell in VS Code.
  - Stockfish was not found on the machine; it will be downloaded later for ground-truth comparison.
- No Python code and no `rag/`, `agent/`, `eval/` or `data/` folders exist yet.

---

## Step 9.1a - Headless UCI Build

### Goal
Give the Python layer an engine executable it can launch as a subprocess without opening a Raylib window.

### Files Created / Modified
```
C_Chess_Engine/
├── main_uci.c   (New)
└── Makefile     (Modified)
```

### Features
- `main_uci.c`: a minimal entry point that calls `Zobrist_Init()`, `TT_Init(64)`, `UCI_Loop()` and `TT_Free()`. It includes no Raylib or `ui/` headers.
- `Makefile`: new `uci` target. `ENGINE_SRC` is derived from the existing `SRC` list with `$(filter engine/%.c,$(SRC))`, so new engine files are picked up automatically. It builds `chess_uci.exe`. The default `all` target is unchanged.

### Result & Developer Notes
`make uci` built cleanly with no Raylib flags. A UCI session (`uci`, `isready`, `position startpos`, `go depth 4`, `quit`) returned output identical to `game.exe uci`: the same node counts at each depth and `bestmove b1c3`. `make` still builds `game.exe`. No bugs were found in this step.

---

## Step 9.1b - UCI Patches (Root Hash Key and `go movetime`)

### Goal
Make the UCI interface usable for programmatic analysis: every position received over UCI gets a valid root hash key, and `go movetime N` gives a bounded-time search.

### Files Modified
```
engine/
└── uci.c
```

### Features
- Added `#include "zobrist.h"`.
- `ParsePosition()`: after each `Board_FromFEN(...)` call (both the `startpos` and the `fen` branch), added `board->hashKey = Zobrist_GenerateKey(board);`.
- `ParseGo()`: added `movetime` parsing (`strstr` for `"movetime"`, `atoi(ptr + 9)`), and `if(movetime > 0) allottedTime = movetime;` placed after the safety-buffer line, so a fixed per-move time overrides the clock-based allocation.
- No search, evaluation or move generation code was touched.

### Bugs & Fixes
- **Root hash not set over UCI:** neither `Board_Init()` nor `Board_FromFEN()` sets `hashKey` (no reference in `board.c` or `fen.c`). `MakeMove()` recomputes the full key with `Zobrist_GenerateKey()` after every move (`makemove.c:161`), so only the root position with no moves applied was affected. The GUI sets the key manually in `main.c`, but `ParsePosition()` did not, so for `position startpos` or `position fen ...` the root key was indeterminate on the first command and a leftover from the previous position afterwards. The root TT probe could therefore return a move for the wrong position (affects ordering only, since root cutoffs are blocked), and the root result was stored under a wrong key, which could pollute a later search. Fixed by generating the key in `ParsePosition()`. The practical effect was not measured before and after.
- **`go movetime` unsupported:** only `depth`, `wtime`, `btime`, `winc` and `binc` were parsed, so `go movetime N` would have run with the default depth 64 and no time limit (concluded from reading the code; the old version was not run). Fixed as above.

### Result & Developer Notes
`make uci` compiled cleanly. `go movetime 500` from the start position stopped after depth 6 and `go movetime 300` after depth 5, each returning a legal `bestmove` instead of searching to depth 64. Wall-clock times were not measured, so the limit is inferred from the depth reached. `position startpos moves e2e4 e7e5` produced a different search from the bare start position, as expected. A FEN loaded directly (the position after 1.e4) and the start FEN followed by `moves e2e4` produced identical output (same node counts at every depth, `bestmove e7e5`), so `position fen ... moves ...` parses correctly. This does not test the root hash fix, since both paths hash correctly after a move.

Known limitations, to handle in the Python wrapper:
- The `movetime` value skips the 50 ms safety buffer, and the time check runs every 2048 nodes, so a search can slightly overshoot the requested time.
- From reading the code (not run): in a checkmate or stalemate position the root returns before any move is stored, so `bestmove` prints `a8a8`, the zero-initialised `Move`.
- `search.c` prints `==== ITERATIVE DEEPENING ====` banner lines to stdout, so the parser must ignore every line that is not `info` or `bestmove`.

---

## Step 9.1c - Git Housekeeping

### Goal
Keep build artifacts and upcoming Python-side files out of version control, and commit Step 9.1.

### Files Modified / Created
```
C_Chess_Engine/
├── .gitignore               (Modified)
└── docs/
    └── Phase9_Notes.md      (New)
```

### Features
- `.gitignore`: added `chess_uci.exe`, `data/chroma/`, `.env`, `__pycache__/`, `*.pyc` and `.venv/`. The vector store, API keys, Python caches and the virtual environment are excluded before any of them exist.
- Committed Step 9.1 on branch `phase9-rag-coach` as "Phase 9.1: headless UCI build, uci.c hash fix and go movetime".

### Result & Developer Notes
Before committing, `git status` listed only the intended changes (`.gitignore`, `Makefile`, `engine/uci.c`, `main_uci.c`, `docs/Phase9_Notes.md`), and `chess_uci.exe` was not listed, confirming it is ignored. After the commit the working tree was clean. No bugs in this step.

---