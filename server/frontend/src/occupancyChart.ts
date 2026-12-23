// SPDX-License-Identifier: MPL-2.0
import type { ChartData } from "chart.js";
import type { Timeline } from "./api/client";

type Point = { x: number; y: number | null };

/** The lines of a chart over time. */
export type TimeData = ChartData<"line", Point[]>;

/** The timeline's `bucket` of a point per day, for ranges over 31 days: the backend's `DAY`. */
const DAY = 86400;

/** The colour of the total's line: black, emphasised, apart from every room's colour. */
export const TOTAL_COLOR = "#000";

/** Line colours of the rooms; no red, which marks faults. */
const palette = [
  "#1677ff",
  "#fa8c16",
  "#52c41a",
  "#722ed1",
  "#13c2c2",
  "#eb2f96",
  "#a0d911",
  "#faad14",
  "#2f54eb",
];

/** The colour of the i-th room (rooms sorted by name), the same in every chart. */
export function roomColor(i: number) {
  const color = palette[i % palette.length];
  return { borderColor: color, backgroundColor: color };
}

/**
 * `[time, count]` pairs as chart points. The count is `null` for a bucket after now, which the
 * generated types cannot express.
 */
function chartPoints(points: number[][]): Point[] {
  return points.map(([t, count]) => ({ x: t * 1000, y: count ?? null }));
}

/** Title of an axis, saying what a bucketed point shows. */
export function axisTitle(title: string, bucket: number | undefined): string {
  if (!bucket) return title;
  if (bucket === DAY) return `${title}, maximum per day`;
  const minutes = bucket / 60;
  const length =
    minutes < 60
      ? `${minutes} minutes`
      : minutes === 60
        ? "hour"
        : `${minutes / 60} hours`;
  return `${title}, maximum per ${length}`;
}

/** A room's line in the chart: its occupancy or its entries. */
export type Line = "occupancy" | "entries";

/**
 * The occupancy of the total and of each room on the left axis, and the daily entries into each
 * room as dashed lines on the right axis (a point per day, at the day's last entry); `totalShown`
 * and `roomShown` tell which lines are shown.
 */
export function chartData(
  timeline: Timeline,
  totalShown: boolean,
  roomShown: (room: number, line: Line) => boolean,
): TimeData {
  return {
    datasets: [
      {
        label: "Total occupancy",
        data: chartPoints(timeline.total),
        borderColor: TOTAL_COLOR,
        backgroundColor: TOTAL_COLOR,
        borderWidth: 3,
        hidden: !totalShown,
      },
      ...timeline.rooms.map((room, i) => ({
        label: `Occupancy ${room.name}`,
        data: chartPoints(room.occupancy),
        borderWidth: 1.5,
        hidden: !roomShown(room.id, "occupancy"),
        ...roomColor(i),
      })),
      ...timeline.rooms.map((room, i) => ({
        label: `Entries ${room.name}`,
        data: chartPoints(room.entries),
        yAxisID: "y2",
        borderWidth: 1.5,
        borderDash: [6, 4],
        // One point per day, so the points are drawn.
        pointRadius: 3,
        hidden: !roomShown(room.id, "entries"),
        ...roomColor(i),
      })),
    ],
  };
}
