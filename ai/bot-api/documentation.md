---
status: draft
verified: ex-15 @ 6ca2532a46; preliminary design 2026-12-09
---
# Game mechanics documentation for the LLM controller

**Covers:** `simutrans/text/<language>/<page>.txt`, `gui/help_frame.cc`,
`gui/components/gui_flowtext.cc`, the proposed `ai/bot-api/overlays/` API overlays and the proposed
Local API `get_help` method.

Read when deciding how the MCP Adapter exposes game mechanics to the LLM, adding API-specific
help, changing the in-game help files, or reviewing the boundary between player documentation and
controller documentation.

Code claims are `[CODE ex-15 @ 6ca2532a46]` unless tagged otherwise. Design proposals are
`[UNVERIFIED]` and are not implemented.

## Principle

The player help pages are the canonical explanation of game mechanics. An LLM controller needs the
same mechanics: how signals reserve a block, how a schedule and Consist Order interact, how
depot maintenance and replenishment work, how the Credit Rating and Term-Debt Limit constrain
borrowing, and so on. Repeating those explanations in a separate MCP manual would create a second
source that drifts from the player documentation.

The design therefore uses the player help page as the mechanics source and adds a separate,
English-only **API Overlay** for the controller-facing material: tool names, arguments, units,
limits, read-model fields, failure modes, examples and authority notes. The player page explains
the game; the API Overlay explains how the controller acts on it.

## Current help system

- Help pages are plain HTML-like files under `simutrans/text/<language>/<page>.txt`. The supported
  tags are `<title>`, `<h1>`, `<strong>`, `<em>`, `<i>`, `<p>`, `<br>` and `<a href="...">`
  [CODE gui/components/gui_flowtext.cc].
- `load_text` in `gui/help_frame.cc` builds `text/<language>/<page>.txt`, falls back to the base language
  and then to `text/en/`, reads the raw file and converts legacy Latin encodings to UTF-8
  [CODE gui/help_frame.cc].
- `gui_flowtext_intern_t::set_text` parses the tags. An unknown tag is ignored, but the text
  between the unknown opening and closing tags is still rendered [CODE
  gui/components/gui_flowtext.cc]. The parser has no comment, include or hidden-block syntax.
- The help index and its categories are built in `gui/help_frame.cc`. A page's title comes from
  the first `<title>` within the first 1024 bytes. A new player page needs an index entry and,
  when it is context help, a `get_help_filename()` override on the owning window.
- The player pages are translated and follow the rules in the `help-text-writing` skill. They use
  ASCII, define game terms at first use and link to the canonical article.

## Recommendation: same source, separate API Overlay

[UNVERIFIED]

Keep the player help pages as they are and add an English API Overlay per topic, shipped with the
MCP Adapter:

```
ai/bot-api/overlays/
    index.tab
    financing.md
    signals_overview.md
    depot.md
    schedule.md
    ...
```

The MCP Adapter exposes two read-only resources:

- `simutrans://help/index` - the list of topics, with a one-line description and the tool names
  that use the topic.
- `simutrans://help/<topic>` - the player mechanics page converted from the HTML-like tags to
  Markdown or plain text, followed by the API Overlay for that topic.

The adapter obtains the player page through a new Local API method `get_help(topic)`. The game
reuses `help_frame_t::load_text` and therefore the language fallback and the data-directory logic.
The adapter composes the result with its own overlay. The adapter may also read
`simutrans/text/en/<page>.txt` directly if it is configured with the game data directory; the
Local API method is preferred because the game owns the path and the fallback.

The adapter converts `<a href="other.txt">` links to `simutrans://help/<other>` URIs, so the LLM
can follow the same cross-references as the player. The adapter caches a topic by topic name and
game build revision; a help-file change invalidates the cache.

Tool descriptions include a `help_topic` name. A `get_help(topic)` tool or a `search_help(query)`
tool lets the LLM fetch a topic on demand instead of carrying every page in its context. The
resource and tool forms are equivalent; the adapter can expose both.

## Why not put hidden sections in the player files

The same-file approach is possible, but it has four costs:

1. **The parser does not hide content today.** Unknown tags are ignored and their text is
   rendered. A hidden block needs a new state in `gui_flowtext_intern_t::set_text`, shared with
   every help and info window. The block tag must avoid the existing tag prefixes; `<a...>` is
   parsed as a link, for example. A tag such as `<mcp>`/`</mcp>` plus a skip state is the
   smallest change.
2. **The player files are translated.** API sections in every language file would either be
   translated (wrong audience and vocabulary) or require a rule that translators preserve an
   English block verbatim. A translator can silently break the block or translate the tool names.
3. **The player help audit is player-focused.** `help-text-writing` assumes a player who knows
   basic transport concepts and no Simutrans system. API text uses code entities, units, limits
   and failure modes. Mixing both audiences in one page makes both audits harder and invites
   player-visible leakage.
4. **A malformed tag can leak API text into the player viewer.** The parser is permissive; a
   missing closing tag would render the API section or swallow the rest of the player page.

The separate overlay avoids the parser change, keeps the player pages clean and translatable, and
lets the API text use Markdown and code conventions that the player viewer does not support.

If the same-file approach is preferred, the minimum implementation is:

- add `<mcp>`/`</mcp>` block support to `gui_flowtext_intern_t::set_text`; the in-game viewer
  skips the block;
- keep the block English-only and add a translator instruction to preserve it;
- extract the block in the MCP Adapter with a small parser;
- test that a page with an API block renders without the API text and that the adapter returns
  the full block.

That is a small parser change plus tests and a translation rule. The separate overlay is
the lower-risk design.

## Content split

[UNVERIFIED]

| Player help page | API Overlay |
| --- | --- |
| What the mechanic does and why it matters | Which tool implements it, with arguments and units |
| The window, controls and visible consequences | The read-model fields the LLM needs before acting |
| Links to the other player pages | Links to the player page and the tool schema |
| Game terms defined for a player | Code entity names, limits, failure modes and examples |
| Translated | English only |

The API Overlay must not define a game term differently from the player page. It links to the
player topic and adds only controller-specific material. If the overlay needs to explain a
mechanic, the player page is missing that explanation and should be corrected first.

The first-release topics map to the tools:

| Topic | Tools |
| --- | --- |
| `financing`, `finances` | `get_finance`, `issue_loan`, `repay_loan`, `refinance_loan`, `issue_equity`, `buy_back_equity`, `set_dividend_policy` |
| `schedule`, `consist_order` | `list_lines`, `get_line`, `create_service`, `adjust_service` |
| `depot`, `fleet_management` | `list_vehicles`, `adjust_service`, `dispose_assets` |
| `signals_overview`, `signals_working_methods` | `build_infrastructure` |
| `way_wear`, `depot` | `build_infrastructure`, `infrastructure_summary` |
| `industry_info`, `citywindow` | `list_industries`, `list_cities`, `world_overview` |

The exact topic list follows the player help index and the tools in
[runtime](runtime.md). The mapping is data in `ai/bot-api/overlays/index.tab`, not code.

## Authorship and maintenance

[UNVERIFIED]

- The player pages remain player-facing and follow `help-text-writing`. The queued player-doc
  update is the point at which the mechanics text is corrected.
- The API Overlays follow the `document-writing` and `theory-of-mind` rules: exact code entities,
  defined units, explicit limits and conditions, no player-help assumptions.
- When a mechanic changes, update the player page first; update the overlay only when the tool,
  argument, unit or limit changes. The MCP resource is composed at request time, so the mechanics
  text is not copied.
- Do not put API text under `simutrans/text/<language>/`. The in-game help index, the translators
  and the player viewer never see it.
- The adapter ships an overlay revision with its tool schema; the `help/index` resource states
  the revision. A mismatch between the game build and the overlay revision is reported in the
  resource, not silently ignored.

## Code size

[UNVERIFIED]

The documentation bridge is a small task: about **200 to 400 added code lines across 3 to 5
files** for the `get_help` method, the help-page converter, the MCP resources and the overlay
index. It is larger than the City growth margin rule change but far smaller than the finance or
planning packages. The API Overlay content is written alongside the queued player-doc update and is
not included in the code estimate. The same-file hidden-block alternative adds a parser change and
tests.

## Tests

[UNVERIFIED]

1. `get_help(topic)` returns the English player page for every topic in the help index, including
   the base-language and English fallbacks.
2. The converter strips the supported tags, preserves paragraph and link structure, and emits no
   raw `<...>` markup.
3. Every tool in the MCP Adapter has a `help_topic` that resolves in `ai/bot-api/overlays/index.tab`.
4. `simutrans://help/<topic>` returns the player text followed by the overlay; a missing overlay
   is reported, not silently omitted.
5. Links in the player page become `simutrans://help/<topic>` URIs and resolve.
6. The player help viewer renders the pages unchanged; the overlay approach makes no parser
   change.
7. If the hidden-block alternative is used: a page with `<mcp>` content renders without the API
   text, and the adapter extracts it exactly.

## Open questions

- The API Overlays live under `ai/bot-api/overlays/` because the project rule keeps AI-facing
  documentation in `ai/`. The MCP Adapter package copies them at build time. Should the packaged
  copy be generated from the `ai/` source or checked in separately? The design recommends a
  generated copy.
- Should the adapter get the player page through `get_help(topic)` or read
  `simutrans/text/en/<page>.txt` directly? The design recommends the Local API method.
- Should the LLM receive the full help index at connect time or fetch topics on demand? The design
  recommends an index resource plus a `get_help`/`search_help` tool, so the context stays small.
- Should the overlay be versioned with the tool schema or with the game build? The design
  recommends the adapter/tool-schema revision, with the game build recorded in the resource.
- Should the same-file hidden-block alternative be kept as a fallback for pakset-specific help
  pages? The design recommends the separate overlay for all pages, including pakset pages.
