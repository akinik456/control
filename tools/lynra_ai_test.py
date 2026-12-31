#!/usr/bin/env python3
"""LynraControl: one paid API call, no device connection or firmware edits."""
import argparse
import getpass
import json
import os
import sys
import urllib.error
import urllib.request
from datetime import datetime
from pathlib import Path

TASK = ("I2 ON ve I4 OFF ise Q3, kosul 7 saniye kesintisiz dogru "
        "kaldiktan sonra ON olsun. Kosul bozuldugunda Q3 2 saniye sonra OFF olsun.")
MODELS = {"luna": ("gpt-6-luna", 0.10, 0.50),
          "terra": ("gpt-6.1-terra", 1.0, 5.0)}

def obj(properties):
    return {"type": "object", "properties": properties,
            "required": list(properties), "additionalProperties": False}

def enum(values, typ="string"):
    return {"type": typ, "enum": values}

PIN = enum([1, 2, 3, 4], "integer")
SCHEMA = obj({
    "name": {"type": "string"},
    "logicOperator": enum(["and", "or"]),
    "conditions": {"type": "array", "items": obj({
        "inputIndex": PIN, "trigger": enum(["highLevel", "lowLevel"])} )},
    "action": obj({
        "type": enum(["onOffDelay", "setOutput"]),
        "outputIndex": PIN,
        "timerTHMs": {"type": "integer"},
        "timerTLMs": {"type": "integer"},
    }),
})
INSTRUCTIONS = """Translate the user's Turkish request into one LynraControl rule.
Available inputs I1-I4, outputs Q1-Q4. Use highLevel for ON and lowLevel for OFF.
logicOperator joins all input conditions. onOffDelay activates output after
the condition remains true for timerTHMs milliseconds, and deactivates it
after the condition remains false for timerTLMs milliseconds.
setOutput is immediate, both delays zero. Durations are nonnegative integer
milliseconds. Name the program briefly. Return only the requested schema.
Do not add unrelated inputs or actions."""

def validate(rule):
    if not isinstance(rule, dict) or set(rule) != set(SCHEMA["properties"]):
        raise ValueError("Rule fields")
    if not isinstance(rule["name"], str) or not 0 < len(rule["name"].strip()) <= 80:
        raise ValueError("Invalid program name")
    if rule["logicOperator"] != "and":
        raise ValueError("Expected AND")
    conditions = rule["conditions"]
    if not isinstance(conditions, list) or len(conditions) != 2:
        raise ValueError("Expected two conditions")
    pairs = []
    for c in conditions:
        if not isinstance(c, dict) or set(c) != {"inputIndex", "trigger"}:
            raise ValueError("Invalid condition")
        if type(c["inputIndex"]) is not int or not isinstance(c["trigger"], str):
            raise ValueError("Invalid condition types")
        pairs.append((c["inputIndex"], c["trigger"]))
    if sorted(pairs) != [(2, "highLevel"), (4, "lowLevel")]:
        raise ValueError("Wrong input or level")
    action = rule["action"]
    expected = {"type": "onOffDelay", "outputIndex": 3,
                "timerTHMs": 7000, "timerTLMs": 2000}
    if not isinstance(action, dict) or action != expected or any(
        type(action[k]) is not int for k in ("outputIndex", "timerTHMs", "timerTLMs")
    ):
        raise ValueError("Wrong action, output or delay")

def program(rule):
    validate(rule)
    conditions = [{"inputIndex": c["inputIndex"],
                   "trigger": c["trigger"],
                   "expectedState": c["trigger"] == "highLevel",
                   "negated": False} for c in rule["conditions"]]
    action = dict(rule["action"], outputState=True, timerTMs=0,
                  timerTHRandom=False, timerTLRandom=False, virtualStart=False,
                  timerRepeat=False, timerRetrigger=False, resetInputIndex=0)
    return {"formatVersion": 2, "name": rule["name"].strip(), "steps": [],
            "controlBlocks": [{"id": "b1", "groups": [{
                "id": "rule_1", "logicOperator": rule["logicOperator"],
                "conditions": conditions, "conditionOperators": ["and"],
                "actions": [action], "outputBehavior": "followCondition",
                "onDelayMs": 0, "offDelayMs": 0, "runPolicy": "repeat",
                "executionMode": "continuous", "retriggerBehavior": "ignore",
                "conditionLostBehavior": "continueRunning"}]}]}

def call_api(key, model):
    payload = {"model": model, "instructions": INSTRUCTIONS, "input": TASK,
               "reasoning": {"effort": "low"}, "max_output_tokens": 1800,
               "store": False, "text": {"format": {"type": "json_schema",
                 "name": "lynra_test_rule", "strict": True, "schema": SCHEMA}}}
    request = urllib.request.Request("https://api.openai.com/v1/responses",
        data=json.dumps(payload).encode("utf-8"), method="POST",
        headers={"Authorization": "Bearer " + key, "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=90) as response:
            return json.load(response)
    except urllib.error.HTTPError as exc:
        try:
            message = json.loads(exc.read()).get("error", {}).get("message", "")
        except Exception:
            message = ""
        # Never report the secret (even if the server mentions a masked key).
        message = str(message).replace(key, "[REDACTED]")
        if "key" in message.lower():
            message = "Check API key, project permissions and model access."
        raise RuntimeError("HTTP %s: %s" % (exc.code, message[:350])) from None

def extract(response):
    if response.get("status") != "completed":
        raise ValueError("Response not completed: " + str(response.get("status")))
    parts = []
    for item in response.get("output", []):
        if item.get("type") != "message":
            continue
        for content in item.get("content", []):
            if content.get("type") == "refusal":
                raise ValueError("Model refused")
            if content.get("type") == "output_text":
                parts.append(content["text"])
    return json.loads("".join(parts))

def self_test():
    rule = {"name": "test", "logicOperator": "and",
            "conditions": [{"inputIndex": 2, "trigger": "highLevel"},
                           {"inputIndex": 4, "trigger": "lowLevel"}],
            "action": {"type": "onOffDelay", "outputIndex": 3,
                       "timerTHMs": 7000, "timerTLMs": 2000}}
    result = program(rule)
    assert result["controlBlocks"][0]["groups"][0]["actions"][0]["timerTHMs"] == 7000
    rule["action"]["timerTHMs"] = 7
    try:
        program(rule)
    except ValueError:
        print("SELF TEST PASS (valid rule accepted, invalid duration rejected)")
        return
    raise AssertionError("Invalid duration accepted")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, default="luna")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
    key = (os.environ.get("OPENAI_API_KEY") or
           getpass.getpass("OpenAI API key (hidden): ")).strip()
    if not key:
        raise ValueError("API key is empty")
    model, input_rate, output_rate = MODELS[args.model]
    print("MODEL:", model)
    print("TASK:", TASK)
    print("Sending one API request...", flush=True)
    response = call_api(key, model)
    usage = response.get("usage") or {}
    print("RESPONSE MODEL:", response.get("model", model))
    if "input_tokens" in usage and "output_tokens" in usage:
        i, o = usage["input_tokens"], usage["output_tokens"]
        cached = (usage.get("input_tokens_details") or {}).get("cached_tokens", 0)
        print("TOKENS: input=%s output=%s cached=%s" % (i, o, cached))
        print("ESTIMATED COST (uncached rates): $%.6f" %
              ((i*input_rate + o*output_rate) / 1_000_000))
    rule = extract(response)
    print("AI RESULT:")
    print(json.dumps(rule, ensure_ascii=True, indent=2))
    result = program(rule)
    print("SEMANTIC PASS (I2 ON AND I4 OFF -> Q3, 7000/2000 ms)")
    path = Path(__file__).resolve().parent / (
        "lynra_ai_" + args.model + "_" + datetime.now().strftime("%Y%m%d_%H%M%S_%f") + ".lynra")
    with path.open("x", encoding="utf-8") as f:
        json.dump(result, f, ensure_ascii=False, indent=2)
    print("PROGRAM SAVED:", path)
    print("No device connected or modified.")

if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print("FAIL:", type(exc).__name__, str(exc))
        sys.exit(1)
