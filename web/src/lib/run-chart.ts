// Geometry for the cost-over-time line. Plain integer arithmetic on integer inputs
// (milliseconds, penalty points); no chart library.

export interface ChartPoint {
  /** Milliseconds since the job was started. */
  ms: number;
  /** Best penalty points at that moment. */
  value: number;
}

export interface ChartBox {
  width: number;
  height: number;
  left: number;
  right: number;
  top: number;
  bottom: number;
}

export interface ChartGeometry {
  /** SVG path data; empty when there are no points. */
  path: string;
  dots: { x: number; y: number; ms: number; value: number }[];
  yMin: number;
  yMax: number;
  /** Right edge of the x axis, in whole seconds. */
  xMaxSeconds: number;
  plot: { x0: number; y0: number; x1: number; y1: number };
}

export function chartGeometry(points: readonly ChartPoint[], box: ChartBox): ChartGeometry {
  const x0 = box.left;
  const x1 = box.width - box.right;
  const y0 = box.top;
  const y1 = box.height - box.bottom;
  const plotW = x1 - x0;
  const plotH = y1 - y0;

  const sorted = [...points].sort((a, b) => a.ms - b.ms);
  const values = sorted.map((p) => p.value);
  const yMin = values.length ? Math.min(...values) : 0;
  const yMax = values.length ? Math.max(...values) : 0;
  const lastMs = sorted.length ? (sorted[sorted.length - 1]?.ms ?? 0) : 0;
  // Whole seconds, rounded up, and never zero, so one point or one instant still has an axis.
  const xMaxSeconds = Math.max(1, Math.ceil(lastMs / 1000));
  const xMaxMs = xMaxSeconds * 1000;
  const span = yMax - yMin;

  const dots = sorted.map((p) => ({
    x: x0 + Math.round((plotW * p.ms) / xMaxMs),
    // A flat series sits on the middle line; otherwise lower cost is lower on the page.
    y: span === 0 ? y0 + Math.round(plotH / 2) : y0 + Math.round((plotH * (yMax - p.value)) / span),
    ms: p.ms,
    value: p.value,
  }));
  const path = dots.map((d, i) => `${i === 0 ? 'M' : 'L'}${d.x} ${d.y}`).join(' ');
  return { path, dots, yMin, yMax, xMaxSeconds, plot: { x0, y0, x1, y1 } };
}

/** 0 -> "0:00", 65000 -> "1:05". Whole seconds, rounded down. */
export function formatElapsed(ms: number): string {
  if (!Number.isInteger(ms) || ms < 0) throw new RangeError(`elapsed must be a non-negative integer of milliseconds: ${ms}`);
  const totalSeconds = (ms - (ms % 1000)) / 1000;
  const ss = totalSeconds % 60;
  const minutes = (totalSeconds - ss) / 60;
  return `${minutes}:${String(ss).padStart(2, '0')}`;
}
