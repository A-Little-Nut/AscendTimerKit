import json
import re
import sys
from pathlib import Path

import pandas as pd

CYCLE_TO_US = 50.0

TRACE_COLOR_PALETTE = [
    "good",
    "thread_state_uninterruptible",
    "rail_response",
    "rail_animation",
    "rail_idle",
    "rail_load",
    "startup",
    "yellow",
    "olive",
    "bad",
    "terrible",
]

TRACE_COLOR_MAP = {
    "AIC": "good",
    "AIV": "thread_state_uninterruptible",
}


def to_number(value, default=0.0):
    value = pd.to_numeric(value, errors="coerce")
    return default if pd.isna(value) else float(value)


def parse_event_name(column):
    for suffix in ["_start_cycle", "_end_cycle", "_duration_us"]:
        if column.endswith(suffix):
            return column[: -len(suffix)]
    return None


def timeline_label(event_name):
    return re.sub(r"_\d+$", "", event_name)


def color_for_event(event_name):
    label = timeline_label(event_name)
    if label in TRACE_COLOR_MAP:
        return TRACE_COLOR_MAP[label]
    extra_palette = TRACE_COLOR_PALETTE[2:]
    TRACE_COLOR_MAP[label] = extra_palette[sum(ord(ch) for ch in label) % len(extra_palette)]
    return TRACE_COLOR_MAP[label]


def lane_name(core_type, sub_id):
    core_type = str(core_type).strip()
    if core_type == "AIC":
        return "AIC"
    if core_type == "AIV":
        return f"AIV_{int(sub_id)}"
    return f"{core_type}_{int(sub_id)}"


def lane_tid(group_id, core_type, sub_id):
    return f"group_{int(group_id)}_{lane_name(core_type, sub_id)}"


def lane_sort_key(group_id, core_type, sub_id):
    core_type = str(core_type).strip()
    if core_type == "AIC":
        lane_idx = 0
    elif core_type == "AIV":
        lane_idx = 1 + int(sub_id)
    else:
        lane_idx = 100 + int(sub_id)
    return int(group_id) * 100 + lane_idx


def find_base_start_cycle(df):
    base_cycle = None
    for col in df.columns:
        if not col.endswith("_start_cycle"):
            continue
        values = pd.to_numeric(df[col], errors="coerce")
        positive_values = values[values > 0]
        if positive_values.empty:
            continue
        col_min = int(positive_values.min())
        base_cycle = col_min if base_cycle is None else min(base_cycle, col_min)
    return base_cycle


def build_lane_metadata(df, pid):
    metadata = [{"ph": "M", "pid": pid, "name": "process_name", "args": {"name": str(pid)}}]
    group_ids = sorted(int(g) for g in pd.to_numeric(df["group_id"], errors="coerce").dropna().unique())
    lanes = []
    for group_id in group_ids:
        lanes.extend([(group_id, "AIC", 0), (group_id, "AIV", 0), (group_id, "AIV", 1)])
    seen = set(lanes)

    for _, row in df.iterrows():
        lane = (
            int(to_number(row["group_id"])),
            str(row["core_type"]).strip(),
            int(to_number(row["sub_group_id"])),
        )
        if lane not in seen:
            seen.add(lane)
            lanes.append(lane)

    for group_id, core_type, sub_id in sorted(lanes, key=lambda item: lane_sort_key(*item)):
        tid = lane_tid(group_id, core_type, sub_id)
        metadata.append({
            "ph": "M",
            "pid": pid,
            "tid": tid,
            "name": "thread_name",
            "args": {"name": f"group {group_id} {lane_name(core_type, sub_id)}"},
        })
        metadata.append({
            "ph": "M",
            "pid": pid,
            "tid": tid,
            "name": "thread_sort_index",
            "args": {"sort_index": lane_sort_key(group_id, core_type, sub_id)},
        })
    return metadata


def collect_events_from_row(row, group_id, base_cycle):
    events = []
    core_type = str(row["core_type"]).strip()
    sub_id = int(to_number(row["sub_group_id"]))

    for col in row.index:
        if not col.endswith("_start_cycle"):
            continue
        event_name = parse_event_name(col)
        if event_name is None or not (event_name.startswith("AIC") or event_name.startswith("AIV")):
            continue

        end_col = col.replace("_start_cycle", "_end_cycle")
        duration_col = col.replace("_start_cycle", "_duration_us")
        start_cycle = int(to_number(row[col]))
        end_cycle = int(to_number(row[end_col])) if end_col in row.index else 0
        duration = to_number(row[duration_col]) if duration_col in row.index else 0.0
        if start_cycle <= 0:
            continue
        if duration == 0.0 and end_cycle > start_cycle:
            duration = (end_cycle - start_cycle) / CYCLE_TO_US
        start_time = (start_cycle - base_cycle) / CYCLE_TO_US
        if start_time >= 0 and duration > 0:
            events.append({
                "name": event_name,
                "start": start_time,
                "start_cycle": start_cycle,
                "end_cycle": end_cycle,
                "duration": duration,
                "core_type": core_type,
                "sub_id": sub_id,
                "group_id": group_id,
            })
    return events


def generate_timeline_json(csv_path, output_json_path, op_name):
    df = pd.read_csv(csv_path)
    df.columns = df.columns.str.strip()
    if "core_type" in df.columns:
        df["core_type"] = df["core_type"].str.strip()

    base_cycle = find_base_start_cycle(df)
    if base_cycle is None:
        print(f"[WARNING] {csv_path}: no valid start_cycle")
        output_json_path.write_text("[]", encoding="utf-8")
        return

    pid = f"rank_{op_name}"
    final_json = build_lane_metadata(df, pid)
    events = []
    for group_id, group_df in df.groupby("group_id"):
        for _, row in group_df.iterrows():
            events.extend(collect_events_from_row(row, group_id, base_cycle))

    for event in sorted(events, key=lambda item: (
        lane_sort_key(item["group_id"], item["core_type"], item["sub_id"]),
        item["start"],
        item["name"],
    )):
        final_json.append({
            "ph": "X",
            "cat": f"{event['core_type'].lower()}_event",
            "pid": pid,
            "tid": lane_tid(event["group_id"], event["core_type"], event["sub_id"]),
            "name": event["name"],
            "ts": round(event["start"], 6),
            "dur": round(event["duration"], 6),
            "cname": color_for_event(event["name"]),
            "args": {
                "group_id": int(event["group_id"]),
                "core_type": str(event["core_type"]),
                "sub_group_id": int(event["sub_id"]),
                "start_cycle": event["start_cycle"],
                "end_cycle": event["end_cycle"],
                "label": timeline_label(event["name"]),
            },
        })

    output_json_path.write_text(json.dumps(final_json, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"[Timeline] {csv_path.name}: {len(events)} events -> {output_json_path}")


def main():
    base_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("./output_timer")
    op_name = sys.argv[2] if len(sys.argv) > 2 else base_dir.name
    data_dir = base_dir / "data"
    if not data_dir.exists():
        print(f"[WARNING] data dir not found: {data_dir}")
        return

    csv_paths = sorted(data_dir.glob("timer_*_timeline.csv"))
    if not csv_paths:
        print(f"[WARNING] no timer_*_timeline.csv under {data_dir}")
        return

    for csv_path in csv_paths:
        json_path = base_dir / f"{csv_path.stem}_{op_name}.json"
        generate_timeline_json(csv_path, json_path, op_name)


if __name__ == "__main__":
    main()

