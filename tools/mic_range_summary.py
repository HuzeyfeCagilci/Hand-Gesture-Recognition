#!/usr/bin/env python3
"""Summarize MicRange UART CSV. Uses Python's standard library only."""
import argparse
import csv
import math
import statistics
import sys

TARGETS = (0, 20, 30, 40, 50, 75, 100, 150, 200, 300, 500, 750, 1000,
           1500, 2000, 3000, 4000, 5000, 6000, 7500, 10000, 12000, 14000,
           16000, 18000, 20000)
COLUMNS = ("range_step", "target_hz", "measured_hz", "rms_ppm", "status",
           "settled", "tone_state", "mic_sai_error", "mic_dma_error",
           "tx_sai_error", "tx_dma_error", "sample_rate_hz")


def read_rows(stream):
    found_header = False
    rows = []
    for number, values in enumerate(csv.reader(stream), 1):
        if not values:
            continue
        if tuple(values) == COLUMNS:
            found_header = True
            continue
        if not found_header:
            continue  # Serial terminal banners before the first header.
        if len(values) != len(COLUMNS):
            raise ValueError(f"Satır {number}: eksik/bozuk CSV kaydı")
        row = dict(zip(COLUMNS, values))
        try:
            for name in COLUMNS:
                if name != "measured_hz":
                    row[name] = int(row[name])
            row["measured_hz"] = None if row["measured_hz"] == "NA" else float(row["measured_hz"])
            measured = row["measured_hz"]
            if measured is not None and (not math.isfinite(measured) or measured < 0):
                raise ValueError("Geçersiz ölçüm")
            step = row["range_step"]
            if not 0 <= step < len(TARGETS) or TARGETS[step] != row["target_hz"]:
                raise ValueError("Frekans/adım uyuşmazlığı")
            if not 45000 <= row["sample_rate_hz"] <= 51000:
                raise ValueError("48 kHz test kaydı değil")
            if row["settled"] not in (0, 1) or row["rms_ppm"] < 0:
                raise ValueError("Geçersiz durum/RMS")
        except ValueError as error:
            raise ValueError(f"Satır {number}: {error}") from error
        rows.append(row)
    if not found_header or not rows:
        raise ValueError("CSV başlığı veya ölçüm bulunamadı; seri kaydı resetten önce başlatın")
    return rows


def summarize(rows, relative_tolerance=0.02, absolute_tolerance=2.0, minimum=15, fraction=0.8):
    summary = []
    for target in TARGETS:
        all_rows = [r for r in rows if r["target_hz"] == target]
        stable = [r for r in all_rows if r["settled"]]
        hardware_error = any(r["status"] < 0 or r["tone_state"] != 1 or
                             any(r[k] for k in ("mic_sai_error", "mic_dma_error",
                                                "tx_sai_error", "tx_dma_error"))
                             for r in all_rows)
        measured = [r["measured_hz"] for r in stable
                    if r["status"] == 2 and r["measured_hz"] is not None]
        tolerance = max(absolute_tolerance, relative_tolerance * target)
        hits = sum(abs(x - target) <= tolerance for x in measured)
        if hardware_error:
            result = "HARDWARE_ERROR"
        elif not all_rows:
            result = "UNTESTED"
        elif len(stable) < minimum:
            result = "INSUFFICIENT"
        elif target == 0:
            result = "BASELINE"
        else:
            result = "PASS" if hits / len(stable) >= fraction else "FAIL"
        summary.append({
            "target_hz": target, "settled_samples": len(stable), "matching_samples": hits,
            "match_pct": round(100.0 * hits / len(stable), 1) if stable and target else "",
            "median_measured_hz": round(statistics.median(measured), 2) if measured else "",
            "median_abs_error_hz": round(statistics.median(abs(x - target) for x in measured), 2)
            if measured and target else "",
            "median_rms_ppm": statistics.median(r["rms_ppm"] for r in stable) if stable else "",
            "result": result,
        })
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv_file", help="UART kaydı; standart girdi için -")
    args = parser.parse_args()
    try:
        if args.csv_file == "-":
            rows = read_rows(sys.stdin)
        else:
            with open(args.csv_file, newline="", encoding="utf-8-sig") as stream:
                rows = read_rows(stream)
        summary = summarize(rows)
    except (OSError, ValueError) as error:
        parser.exit(2, f"Hata: {error}\n")
    writer = csv.DictWriter(sys.stdout, fieldnames=summary[0].keys())
    writer.writeheader()
    writer.writerows(summary)
    passed = [str(r["target_hz"]) for r in summary if r["result"] == "PASS"]
    print("Geçen test noktaları (Hz): " + (", ".join(passed) or "yok"), file=sys.stderr)
    print("Ölçüt: en az 15 kararlı örneğin %80'i ±max(2 Hz, %2) içinde. "
          "Sonuç hoparlör+ortam+mikrofon+FFT zincirine aittir; sürekli bant kanıtı değildir.",
          file=sys.stderr)


if __name__ == "__main__":
    main()
