#!/usr/bin/env python3
"""Rebuild data/model_prices.json from the public LiteLLM price list.

Maintainer tool. BurnDot does not run this. End users update prices with
`burndot --update-prices`, which stores the full list in their chosen folder.
"""

import json
import pathlib
import urllib.request

URL = "https://raw.githubusercontent.com/BerriAI/litellm/main/model_prices_and_context_window.json"
ROOT = pathlib.Path(__file__).resolve().parents[1]
OUT = ROOT / "data" / "model_prices.json"
KEEP_PREFIXES = (
    "claude-",
    "gpt-",
    "o1",
    "o3",
    "o4",
    "grok-",
    "chatgpt-",
    "codex-",
    "gemini-",
    "gemini/",
    "xai/",
    "x-ai/",
    "openai/",
    "anthropic/",
    "anthropic.",
)
TOKEN_KEYS = (
    "input_cost_per_token",
    "output_cost_per_token",
    "cache_read_input_token_cost",
    "cache_creation_input_token_cost",
    "cache_creation_input_token_cost_above_1hr",
)


def interesting(name: str) -> bool:
    lowered = name.lower()
    if lowered.startswith(KEEP_PREFIXES):
        return True
    return any(part in lowered for part in ("anthropic", "openai", "xai", "x-ai"))


def slim(row: dict) -> dict:
    kept = {}
    for key, value in row.items():
        if not isinstance(value, (int, float)) or isinstance(value, bool):
            continue
        if "audio" in key or "batch" in key or "search" in key or "image" in key:
            continue
        if key.startswith(TOKEN_KEYS) or "token_cost" in key or key.endswith("_tokens"):
            kept[key] = value
    return kept


def main() -> None:
    with urllib.request.urlopen(URL, timeout=60) as response:
        payload = json.load(response)
    models = {}
    for name, row in payload.items():
        if not isinstance(name, str) or name.startswith("_") or not isinstance(row, dict):
            continue
        if not interesting(name):
            continue
        compact = slim(row)
        if "input_cost_per_token" in compact and "output_cost_per_token" in compact:
            models[name] = compact

    def alias(target: str, *sources: str) -> None:
        if target in models:
            return
        for source in sources:
            if source in models:
                models[target] = dict(models[source])
                return

    alias("claude-sonnet-4-20250514", "anthropic.claude-sonnet-4-20250514-v1:0")
    alias("claude-opus-4-20250514", "anthropic.claude-opus-4-20250514-v1:0")
    for bare in ("grok-4.5", "grok-4.6", "grok-4.7", "grok-4.3", "grok-build", "grok-code-fast-1"):
        alias(bare, "xai/" + bare)
        alias(bare + "-build", "xai/" + bare, bare)
    document = {
        "_burndot": {
            "source": URL,
            "license": "MIT (Berri AI / LiteLLM), subset plus bare model-id aliases",
            "retrieved": "refresh-manually",
            "entries": len(models),
        }
    }
    document.update(dict(sorted(models.items())))
    OUT.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {OUT} ({len(models)} models)")


if __name__ == "__main__":
    main()
