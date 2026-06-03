#!/usr/bin/env node
"use strict";

const fs = require("fs");
const path = require("path");

const metrics = [
  "segment_open_to_segment_commit_ms",
  "capture_to_segment_commit_ms",
  "segment_commit_to_stt_enqueue_ms",
  "stt_queue_wait_ms",
  "stt_start_to_done_ms",
  "segment_commit_to_stt_done_ms",
  "stt_done_to_source_commit_ms",
  "source_commit_to_translation_enqueue_ms",
  "translation_queue_wait_ms",
  "translation_start_to_done_ms",
  "source_commit_to_translation_done_ms",
  "translation_done_to_overlay_enqueue_ms",
  "translation_done_to_overlay_display_ms",
  "overlay_enqueue_to_paint_ms",
  "source_commit_to_overlay_display_ms",
  "total_segment_open_to_overlay_display_ms",
  "total_audio_to_overlay_ms",
];

const knownEvents = new Set([
  "audio_capture_frame",
  "segment_open",
  "segment_forced_rollover",
  "segment_committed",
  "stt_enqueue",
  "stt_start",
  "stt_done",
  "stt_rescue_start",
  "stt_rescue_done",
  "source_quality_gate",
  "source_text_committed",
  "translation_enqueue",
  "translation_start",
  "translation_done",
  "overlay_enqueue",
  "overlay_paint_or_display",
  "overlay_suppressed_noisy_source",
  "latency_marker",
  "latency_marker_ready",
  "queue_coalesced",
  "queue_backpressure",
  "queue_drop_detected",
]);

function usage() {
  console.error([
    "Usage: node scripts/analyze_latency_parity.js --jsonl PATH [--log PATH]",
    "       [--window name=start,end] [--output PATH]",
    "",
    "Window start/end may be monotonic milliseconds or UTC ISO timestamps.",
  ].join("\n"));
}

function parseArgs(argv) {
  const args = { windows: [] };
  for (let i = 2; i < argv.length; i += 1) {
    const arg = argv[i];
    const next = () => {
      i += 1;
      if (i >= argv.length) throw new Error(`Missing value for ${arg}`);
      return argv[i];
    };
    if (arg === "--jsonl") args.jsonl = next();
    else if (arg === "--log") args.log = next();
    else if (arg === "--output") args.output = next();
    else if (arg === "--window") args.windows.push(parseWindow(next()));
    else if (arg === "--help" || arg === "-h") {
      usage();
      process.exit(0);
    } else {
      throw new Error(`Unknown argument: ${arg}`);
    }
  }
  if (!args.jsonl) throw new Error("--jsonl is required");
  return args;
}

function parseWindow(raw) {
  const eq = raw.indexOf("=");
  if (eq < 1) throw new Error(`Invalid window '${raw}', expected name=start,end`);
  const name = raw.slice(0, eq).trim();
  const range = raw.slice(eq + 1).split(",");
  if (range.length !== 2) throw new Error(`Invalid window '${raw}', expected name=start,end`);
  const start = range[0].trim();
  const end = range[1].trim();
  if (/^\d+$/.test(start) && /^\d+$/.test(end)) {
    return { name, startMs: Number(start), endMs: Number(end) };
  }
  return { name, startUtc: Date.parse(start), endUtc: Date.parse(end) };
}

function asInt(value, fallback = 0) {
  const parsed = Number.parseInt(String(value ?? ""), 10);
  return Number.isFinite(parsed) ? parsed : fallback;
}

function normSeq(value) {
  if (value === undefined || value === null) return "";
  const text = String(value).trim();
  return text.endsWith(".0") ? text.slice(0, -2) : text;
}

function loadJsonl(filePath) {
  const text = fs.readFileSync(filePath, "utf8");
  const events = [];
  text.split(/\r?\n/).forEach((line, index) => {
    const trimmed = line.trim();
    if (!trimmed) return;
    let raw;
    try {
      raw = JSON.parse(trimmed);
    } catch (error) {
      throw new Error(`${filePath}:${index + 1}: invalid JSON: ${error.message}`);
    }
    if (!knownEvents.has(raw.event)) return;
    events.push({
      event: raw.event,
      ts: asInt(raw.monotonic_ms),
      sequenceId: normSeq(raw.sequence_id),
      wallTimeUtc: String(raw.wall_time_utc || ""),
      fields: raw,
    });
  });
  events.sort((left, right) => left.ts - right.ts);
  return events;
}

function markerWindows(events) {
  const pending = new Map();
  const windows = [];
  for (const event of events) {
    if (event.event !== "latency_marker") continue;
    const source = String(event.fields.source || "").trim();
    const phase = String(event.fields.marker_phase || event.fields.phase || "").trim();
    if (!source || !phase) continue;
    if (phase === "start") {
      pending.set(source, event);
    } else if (phase === "end" && pending.has(source)) {
      const start = pending.get(source);
      if (event.ts > start.ts) {
        windows.push({ name: source, startMs: start.ts, endMs: event.ts });
      }
      pending.delete(source);
    }
  }
  return windows;
}

function phaseForEvent(event, windows) {
  if (!windows.length) return "all";
  for (const window of windows) {
    if (window.startMs !== undefined && window.endMs !== undefined) {
      if (event.ts >= window.startMs && event.ts <= window.endMs) return window.name;
    } else if (event.wallTimeUtc) {
      const wall = Date.parse(event.wallTimeUtc);
      if (Number.isFinite(wall) && wall >= window.startUtc && wall <= window.endUtc) return window.name;
    }
  }
  return "outside_windows";
}

function eventDuration(event) {
  if (!event) return null;
  if (event.fields.duration_ms === undefined) return null;
  return asInt(event.fields.duration_ms, -1);
}

function delta(first, second) {
  if (!first || !second || second.ts < first.ts) return null;
  return second.ts - first.ts;
}

function addMetric(target, name, value) {
  if (value !== null && value !== undefined && value >= 0) target[name] = value;
}

function buildUnits(events, windows) {
  const units = new Map();
  const activeOpenByPhase = new Map();
  const lastCaptureByPhase = new Map();
  const eventsByPhase = new Map();
  const phases = windows.length ? windows.map((window) => window.name) : ["all"];
  phases.forEach((phase) => eventsByPhase.set(phase, []));

  for (const event of events) {
    const phase = phaseForEvent(event, windows);
    if (phase === "outside_windows") continue;
    eventsByPhase.get(phase)?.push(event);
    if (event.event === "audio_capture_frame") {
      lastCaptureByPhase.set(phase, event);
      continue;
    }
    if (event.event === "segment_open") {
      activeOpenByPhase.set(phase, event);
    }
    if (!event.sequenceId) continue;
    const key = `${phase}|${event.sequenceId}`;
    if (!units.has(key)) {
      units.set(key, {
        phase,
        sequenceId: event.sequenceId,
        events: new Map(),
        segmentOpenTs: null,
        captureTs: null,
      });
    }
    const unit = units.get(key);
    if (!unit.events.has(event.event)) unit.events.set(event.event, event);
    if (event.event === "segment_committed") {
      if (activeOpenByPhase.has(phase)) unit.segmentOpenTs = activeOpenByPhase.get(phase).ts;
      if (lastCaptureByPhase.has(phase)) unit.captureTs = lastCaptureByPhase.get(phase).ts;
    } else {
      if (unit.segmentOpenTs === null && activeOpenByPhase.has(phase)) {
        unit.segmentOpenTs = activeOpenByPhase.get(phase).ts;
      }
      if (unit.captureTs === null && lastCaptureByPhase.has(phase)) {
        unit.captureTs = lastCaptureByPhase.get(phase).ts;
      }
    }
  }
  return { units, eventsByPhase, phases };
}

function nextEventAfter(events, eventName, afterTs, maxGapMs = 10000) {
  if (afterTs === null || afterTs === undefined) return null;
  for (const event of events) {
    if (event.event !== eventName) continue;
    if (event.ts < afterTs) continue;
    if (event.ts - afterTs > maxGapMs) return null;
    return event;
  }
  return null;
}

function unitMetrics(unit, phaseEvents) {
  const e = (name) => unit.events.get(name) || null;
  const committed = e("segment_committed");
  const sttEnqueue = e("stt_enqueue");
  const sttStart = e("stt_start");
  const sttDone = e("stt_done");
  const sourceCommit = e("source_text_committed");
  const translationEnqueue = e("translation_enqueue");
  const translationStart = e("translation_start");
  const translationDone = e("translation_done");
  let overlayEnqueue = null;
  let overlayDisplay = null;
  if (translationDone) {
    overlayEnqueue = nextEventAfter(phaseEvents, "overlay_enqueue", translationDone.ts);
    overlayDisplay = nextEventAfter(phaseEvents, "overlay_paint_or_display", overlayEnqueue?.ts ?? translationDone.ts);
  }
  const out = {};

  if (unit.segmentOpenTs !== null && committed && committed.ts >= unit.segmentOpenTs) {
    out.segment_open_to_segment_commit_ms = committed.ts - unit.segmentOpenTs;
  }
  if (unit.captureTs !== null && committed && committed.ts >= unit.captureTs) {
    out.capture_to_segment_commit_ms = committed.ts - unit.captureTs;
  }
  addMetric(out, "segment_commit_to_stt_enqueue_ms", delta(committed, sttEnqueue));
  addMetric(out, "stt_queue_wait_ms", eventDuration(sttStart));
  addMetric(out, "stt_start_to_done_ms", delta(sttStart, sttDone));
  addMetric(out, "segment_commit_to_stt_done_ms", delta(committed, sttDone));
  addMetric(out, "stt_done_to_source_commit_ms", delta(sttDone, sourceCommit));
  addMetric(out, "source_commit_to_translation_enqueue_ms", delta(sourceCommit, translationEnqueue));
  addMetric(out, "translation_queue_wait_ms", eventDuration(translationStart));
  addMetric(out, "translation_start_to_done_ms", delta(translationStart, translationDone));
  addMetric(out, "source_commit_to_translation_done_ms", delta(sourceCommit, translationDone));
  addMetric(out, "translation_done_to_overlay_enqueue_ms", delta(translationDone, overlayEnqueue));
  addMetric(out, "translation_done_to_overlay_display_ms", delta(translationDone, overlayDisplay));
  addMetric(out, "overlay_enqueue_to_paint_ms", delta(overlayEnqueue, overlayDisplay));
  addMetric(out, "source_commit_to_overlay_display_ms", delta(sourceCommit, overlayDisplay));
  if (unit.segmentOpenTs !== null && overlayDisplay && overlayDisplay.ts >= unit.segmentOpenTs) {
    out.total_segment_open_to_overlay_display_ms = overlayDisplay.ts - unit.segmentOpenTs;
  }
  if (unit.captureTs !== null && overlayDisplay && overlayDisplay.ts >= unit.captureTs) {
    out.total_audio_to_overlay_ms = overlayDisplay.ts - unit.captureTs;
  }
  return out;
}

function percentile(values, pct) {
  if (!values.length) return null;
  const ordered = [...values].sort((left, right) => left - right);
  if (ordered.length === 1) return ordered[0];
  const rank = (ordered.length - 1) * pct;
  const lower = Math.floor(rank);
  const upper = Math.ceil(rank);
  if (lower === upper) return ordered[lower];
  return Math.round(ordered[lower] * (upper - rank) + ordered[upper] * (rank - lower));
}

function summarize(values) {
  return {
    count: values.length,
    p50: percentile(values, 0.5),
    p75: percentile(values, 0.75),
    p90: percentile(values, 0.9),
    worst: values.length ? Math.max(...values) : null,
  };
}

function fmt(value) {
  return value === null || value === undefined ? "-" : String(value);
}

function table(headers, rows) {
  return [
    `| ${headers.join(" | ")} |`,
    `| ${headers.map(() => "---").join(" | ")} |`,
    ...rows.map((row) => `| ${row.join(" | ")} |`),
  ].join("\n");
}

function collectCounts(events) {
  const counts = new Map();
  let sttMax = 0;
  let translationMax = 0;
  let rescueAccepted = 0;
  for (const event of events) {
    counts.set(event.event, (counts.get(event.event) || 0) + 1);
    if (["stt_enqueue", "stt_start", "stt_done"].includes(event.event)) {
      sttMax = Math.max(sttMax, asInt(event.fields.queue_depth));
    }
    if (["translation_enqueue", "translation_start", "translation_done"].includes(event.event)) {
      translationMax = Math.max(translationMax, asInt(event.fields.queue_depth));
    }
    if (event.event === "stt_rescue_done" && ["1", "true"].includes(String(event.fields.accepted_rescue).toLowerCase())) {
      rescueAccepted += 1;
    }
  }
  return { counts, sttMax, translationMax, rescueAccepted };
}

function textLogCounts(filePath) {
  if (!filePath || !fs.existsSync(filePath)) return null;
  const text = fs.readFileSync(filePath, "utf8");
  return {
    endpointSelected: (text.match(/GENERAL_MODE_ENDPOINT_SELECTED/g) || []).length,
    endpointSwitchScheduled: (text.match(/Scheduling system audio endpoint switch/g) || []).length,
    routingMismatch: (text.match(/SYSTEM_AUDIO_ROUTING_MISMATCH/g) || []).length,
    captureRestart: (text.match(/Restarting WASAPI|WASAPI loopback started|GENERAL_MODE_CAPTURE_FORMAT/g) || []).length,
    providerErrors: (text.match(/provider_error|Permission denied|unable_to_open_audio|TRANSLATION_DONE[^\n]*success=0|STT_DONE[^\n]*success=0/g) || []).length,
    incompleteResponses: (text.match(/incomplete|truncated|finish_reason/g) || []).length,
  };
}

function main() {
  const args = parseArgs(process.argv);
  const events = loadJsonl(args.jsonl);
  const detectedWindows = args.windows.length ? args.windows : markerWindows(events);
  const { units, eventsByPhase, phases } = buildUnits(events, detectedWindows);
  const metricValues = new Map();
  const completeUnits = new Map();

  for (const phase of phases) {
    metricValues.set(phase, new Map(metrics.map((metric) => [metric, []])));
    completeUnits.set(phase, 0);
  }

  for (const unit of units.values()) {
    const values = unitMetrics(unit, eventsByPhase.get(unit.phase) || []);
    if (Object.keys(values).length) completeUnits.set(unit.phase, (completeUnits.get(unit.phase) || 0) + 1);
    for (const [name, value] of Object.entries(values)) {
      metricValues.get(unit.phase)?.get(name)?.push(value);
    }
  }

  const lines = [];
  lines.push("# LiveGame Latency Parity Report", "");
  lines.push(`- JSONL: \`${args.jsonl}\``);
  if (args.log) lines.push(`- Text log: \`${args.log}\``);
  if (detectedWindows.length) {
    lines.push(`- Windows: ${detectedWindows.map((window) => `${window.name}=${window.startMs},${window.endMs}`).join("; ")}`);
  } else {
    lines.push("- Windows: none supplied and no complete latency_marker start/end pairs found; reporting all events together.");
  }
  lines.push("- Timing anchor: `segment_open` is used as the stable speech-start anchor. `total_audio_to_overlay_ms` is reported only when a preceding capture frame can be associated with the segment commit.");
  lines.push("");

  const metricRows = [];
  const jsonSummary = {
    input: { jsonl: args.jsonl, log: args.log || null },
    windows: detectedWindows.map((window) => ({ name: window.name, start_ms: window.startMs, end_ms: window.endMs })),
    metrics: {},
    counts: {},
    endpoint_switch_counts: null,
  };
  for (const metric of metrics) {
    for (const phase of phases) {
      const summary = summarize(metricValues.get(phase).get(metric));
      if (!jsonSummary.metrics[phase]) jsonSummary.metrics[phase] = {};
      jsonSummary.metrics[phase][metric] = summary;
      metricRows.push([phase, metric, String(summary.count), fmt(summary.p50), fmt(summary.p75), fmt(summary.p90), fmt(summary.worst)]);
    }
  }
  lines.push("## Stage Latency Percentiles");
  lines.push(table(["phase", "metric", "count", "p50", "p75", "p90", "worst"], metricRows), "");

  const countRows = [];
  for (const phase of phases) {
    const phaseEvents = eventsByPhase.get(phase) || [];
    const c = collectCounts(phaseEvents);
    const count = (name) => String(c.counts.get(name) || 0);
    jsonSummary.counts[phase] = {
      events: phaseEvents.length,
      units: completeUnits.get(phase) || 0,
      audio_frames: c.counts.get("audio_capture_frame") || 0,
      segment_open: c.counts.get("segment_open") || 0,
      segment_committed: c.counts.get("segment_committed") || 0,
      forced_rollover: c.counts.get("segment_forced_rollover") || 0,
      stt_enqueue: c.counts.get("stt_enqueue") || 0,
      stt_done: c.counts.get("stt_done") || 0,
      stt_rescue_start: c.counts.get("stt_rescue_start") || 0,
      stt_rescue_done: c.counts.get("stt_rescue_done") || 0,
      stt_rescue_accepted: c.rescueAccepted,
      source_text_committed: c.counts.get("source_text_committed") || 0,
      translation_enqueue: c.counts.get("translation_enqueue") || 0,
      translation_done: c.counts.get("translation_done") || 0,
      overlay_enqueue: c.counts.get("overlay_enqueue") || 0,
      overlay_paint_or_display: c.counts.get("overlay_paint_or_display") || 0,
      stt_queue_max_depth: c.sttMax,
      translation_queue_max_depth: c.translationMax,
      overlay_suppressed: c.counts.get("overlay_suppressed_noisy_source") || 0,
      queue_coalesced: c.counts.get("queue_coalesced") || 0,
      queue_backpressure: c.counts.get("queue_backpressure") || 0,
      queue_drop: c.counts.get("queue_drop_detected") || 0,
    };
    countRows.push([
      phase,
      String(phaseEvents.length),
      String(completeUnits.get(phase) || 0),
      count("audio_capture_frame"),
      count("segment_open"),
      count("segment_committed"),
      count("segment_forced_rollover"),
      count("stt_enqueue"),
      count("stt_done"),
      count("stt_rescue_start"),
      count("stt_rescue_done"),
      String(c.rescueAccepted),
      count("source_text_committed"),
      count("translation_enqueue"),
      count("translation_done"),
      count("overlay_enqueue"),
      count("overlay_paint_or_display"),
      String(c.sttMax),
      String(c.translationMax),
      count("overlay_suppressed_noisy_source"),
      count("queue_coalesced"),
      count("queue_backpressure"),
      count("queue_drop_detected"),
    ]);
  }
  lines.push("## Event Counts");
  lines.push(table([
    "phase", "events", "units", "audio_frames", "segment_open", "segment_committed",
    "forced_rollover", "stt_enqueue", "stt_done", "rescue_start", "rescue_done",
    "rescue_accepted", "source_commits", "translation_enqueue", "translation_done",
    "overlay_enqueue", "overlay_display", "stt_q_max", "translation_q_max", "overlay_suppressed",
    "queue_coalesced", "queue_backpressure", "queue_drop",
  ], countRows), "");

  const switchCounts = textLogCounts(args.log);
  if (switchCounts) {
    jsonSummary.endpoint_switch_counts = switchCounts;
    lines.push("## Endpoint/Switch Counts");
    lines.push(table(
      ["endpoint_selected", "endpoint_switch_scheduled", "routing_mismatch", "capture_restart", "provider_errors", "incomplete_responses"],
      [[
        String(switchCounts.endpointSelected),
        String(switchCounts.endpointSwitchScheduled),
        String(switchCounts.routingMismatch),
        String(switchCounts.captureRestart),
        String(switchCounts.providerErrors),
        String(switchCounts.incompleteResponses),
      ]],
    ), "");
  }

  const report = `${lines.join("\n")}\n`;
  if (args.output) {
    fs.mkdirSync(path.dirname(args.output), { recursive: true });
    fs.writeFileSync(args.output, report, "utf8");
    const parsed = path.parse(args.output);
    const jsonPath = path.join(parsed.dir, `${parsed.name}.json`);
    fs.writeFileSync(jsonPath, `${JSON.stringify(jsonSummary, null, 2)}\n`, "utf8");
  }
  process.stdout.write(report);
}

try {
  main();
} catch (error) {
  console.error(error.message);
  usage();
  process.exit(1);
}
