#!/usr/bin/env python3
"""Rebuild data/model_prices.json from the public LiteLLM price list.

Maintainer tool. BurnDot does not run this. End users update prices with
`burndot --update-prices`, which stores the full list in their chosen folder.

`--only zai/ moonshot/` refreshes just the rows whose names start with those prefixes and keeps the rest of
the snapshot as it is, so one vendor can be added without moving every other price.
"""

import argparse
import datetime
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
# First-party rows of vendors whose agents log bare model ids, kept for their own model families only
# (Alibaba's and Mistral's platforms also resell DeepSeek, GLM and Kimi; those rows stay out). src/pricing.cpp tries the same
# prefixes for the same families.
FIRST_PARTY = {
    "zai/": ("glm-",),
    "moonshot/": ("kimi-", "moonshot-"),
    "dashscope/": ("qwen", "qwq-"),
    "mistral/": ("mistral-", "devstral-", "codestral-", "magistral-", "ministral-", "pixtral-", "open-mistral-",
                 "open-mixtral-"),
    # Text models only: LiteLLM lists MiniMax's speech, video and image models under the same prefix.
    "minimax/": ("minimax-m",),
}
# Rows and cache-hit prices the vendors publish that LiteLLM lacks, added over its rows (USD per token).
# Read 2026-12-06 from https://docs.z.ai/guides/overview/pricing,
# https://www.alibabacloud.com/help/en/model-studio/model-pricing (International) and
# https://platform.kimi.ai/docs/pricing/chat; MiniMax 2026-12-22 from https://platform.minimax.io/docs/pricing/overview.
OFFICIAL = {
    "zai/glm-5.4": {"input_cost_per_token": 1.4e-6, "cache_read_input_token_cost": 0.26e-6,
                    "output_cost_per_token": 4.4e-6},
    "zai/glm-5.3-flashx": {"input_cost_per_token": 0.37e-6, "cache_read_input_token_cost": 0.075e-6,
                           "output_cost_per_token": 1.25e-6},
    "zai/glm-4.7-flashx": {"input_cost_per_token": 0.07e-6, "cache_read_input_token_cost": 0.01e-6,
                           "output_cost_per_token": 0.4e-6},
    "zai/glm-4.6v": {"input_cost_per_token": 0.3e-6, "cache_read_input_token_cost": 0.05e-6,
                     "output_cost_per_token": 0.9e-6},
    "zai/glm-4.6v-flashx": {"input_cost_per_token": 0.04e-6, "cache_read_input_token_cost": 0.004e-6,
                            "output_cost_per_token": 0.4e-6},
    "zai/glm-4.6v-flash": {"input_cost_per_token": 0.0, "output_cost_per_token": 0.0},
    "zai/glm-4.5": {"cache_read_input_token_cost": 0.11e-6},
    "zai/glm-4.5-x": {"cache_read_input_token_cost": 0.45e-6},
    "zai/glm-4.5-air": {"cache_read_input_token_cost": 0.03e-6},
    "zai/glm-4.5-airx": {"cache_read_input_token_cost": 0.22e-6},
    "zai/glm-4.5v": {"cache_read_input_token_cost": 0.11e-6},
    "dashscope/qwen3.6-plus": {"tiered_pricing": [
        {"range": [0, 256000.0], "input_cost_per_token": 0.5e-6, "output_cost_per_token": 3.0e-6},
        {"range": [256000.0, 1000000.0], "input_cost_per_token": 2.0e-6, "output_cost_per_token": 6.0e-6}]},
    "dashscope/qwen3.7-flash": {"tiered_pricing": [
        {"range": [0, 32000.0], "input_cost_per_token": 0.03e-6, "output_cost_per_token": 0.13e-6},
        {"range": [32000.0, 256000.0], "input_cost_per_token": 0.1e-6, "output_cost_per_token": 0.4e-6},
        {"range": [256000.0, 1000000.0], "input_cost_per_token": 0.2e-6, "output_cost_per_token": 0.8e-6}]},
    "dashscope/qwen3.6-flash": {"tiered_pricing": [
        {"range": [0, 256000.0], "input_cost_per_token": 0.25e-6, "output_cost_per_token": 1.5e-6},
        {"range": [256000.0, 1000000.0], "input_cost_per_token": 1.0e-6, "output_cost_per_token": 4.0e-6}]},
    "dashscope/qwen3.5-flash": {"input_cost_per_token": 0.1e-6, "output_cost_per_token": 0.4e-6},
    "moonshot/kimi-k2.7-code-highspeed": {"input_cost_per_token": 1.9e-6, "cache_read_input_token_cost": 0.38e-6,
                                          "output_cost_per_token": 8.0e-6},
    "minimax/MiniMax-M3": {"tiered_pricing": [
        {"range": [0, 512000.0], "input_cost_per_token": 0.3e-6, "cache_read_input_token_cost": 0.06e-6,
         "output_cost_per_token": 1.2e-6},
        {"range": [512000.0, 1000000.0], "input_cost_per_token": 0.6e-6, "cache_read_input_token_cost": 0.12e-6,
         "output_cost_per_token": 2.4e-6}]},
    "minimax/MiniMax-M4": {"input_cost_per_token": 0.8e-6, "cache_read_input_token_cost": 0.05e-6,
                           "output_cost_per_token": 3.1e-6},
    "minimax/MiniMax-M4-Highspeed": {"input_cost_per_token": 1.6e-6, "cache_read_input_token_cost": 0.1e-6,
                                     "output_cost_per_token": 6.2e-6},
}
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
    for prefix, families in FIRST_PARTY.items():
        if lowered.startswith(prefix):
            return lowered[len(prefix):].startswith(families)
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
    tiers = slim_tiers(row.get("tiered_pricing"))
    if tiers:
        kept["tiered_pricing"] = tiers
        # BurnDot prices a tiered row by the band the prompt falls in; it needs no flat rate.
        kept.setdefault("input_cost_per_token", tiers[0]["input_cost_per_token"])
        kept.setdefault("output_cost_per_token", tiers[0]["output_cost_per_token"])
    return kept


def slim_tiers(tiers) -> list:
    """Prompt-size bands ("tiered_pricing"), or [] if any band lacks a range or a token rate."""
    if not isinstance(tiers, list):
        return []
    kept = []
    for band in tiers:
        if not isinstance(band, dict) or not isinstance(band.get("range"), list):
            return []
        compact = {key: value for key, value in slim(band).items() if key != "tiered_pricing"}
        if "input_cost_per_token" not in compact or "output_cost_per_token" not in compact:
            return []
        compact["range"] = band["range"]
        kept.append(compact)
    return kept


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", nargs="+", metavar="PREFIX", help="refresh only rows starting with these prefixes")
    args = parser.parse_args()
    with urllib.request.urlopen(URL, timeout=60) as response:
        payload = json.load(response)
    models = {}
    for name, row in payload.items():
        if not isinstance(name, str) or name.startswith("_") or not isinstance(row, dict):
            continue
        if not interesting(name):
            continue
        if args.only and not name.startswith(tuple(args.only)):
            continue
        compact = slim(row)
        if "input_cost_per_token" in compact and "output_cost_per_token" in compact:
            models[name] = compact
    for name, row in OFFICIAL.items():
        if args.only and not name.startswith(tuple(args.only)):
            continue
        merged = slim({**payload.get(name, {}), **row})
        if "input_cost_per_token" in merged and "output_cost_per_token" in merged:
            models[name] = merged
    retrieved = "refresh-manually"
    if args.only:
        old = json.loads(OUT.read_text(encoding="utf-8"))
        note = old.pop("_burndot", {})
        today = datetime.date.today().isoformat()
        retrieved = f"{note.get('retrieved', 'unknown')}; {', '.join(args.only)} rows {today}"
        for name, row in old.items():
            if not name.startswith(tuple(args.only)):
                models.setdefault(name, row)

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
            "entries": len(models),
            "license": "MIT (Berri AI / LiteLLM), subset plus bare model-id aliases and vendor list prices",
            "retrieved": retrieved,
            "source": URL,
        }
    }
    document.update(dict(sorted(models.items())))
    OUT.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {OUT} ({len(models)} models)")


if __name__ == "__main__":
    main()
