// SPDX-License-Identifier: MPL-2.0
import { useState } from "react";
import { Alert, Card, Col, Row } from "antd";
import { useSearchParams } from "react-router";
import { useOccupancy, useTimeline } from "../api/queries";
import OccupancySummary from "../components/OccupancySummary";
import RoomOccupancyTable from "../components/RoomOccupancyTable";
import TimeChart, { type View } from "../components/TimeChart";
import { axisTitle, chartData, type Line } from "../occupancyChart";
import {
  bounds,
  formatRange,
  parseRange,
  presetRange,
  type DayRange,
} from "../range";
import { useToday } from "../time";

/** Longest range of the chart: `MAX_DAILY_DAYS` of the backend's timeline API. */
const MAX_DAYS = 3660;

/** The Monitoring page (`/`). */
export default function Monitoring() {
  const [params, setParams] = useSearchParams();
  // The zoomed-in interval of the chart, if any; otherwise its whole range of days.
  const [view, setView] = useState<View | undefined>();
  // The total line, shown at first, and per room which of its lines is shown (`null` for none):
  // never both, to keep the chart readable; the occupancy at first.
  const [totalShown, setTotalShown] = useState(true);
  const [roomLines, setRoomLines] = useState<Map<number, Line | null>>(
    new Map(),
  );
  const lineOf = (lines: Map<number, Line | null>, room: number) =>
    lines.has(room) ? lines.get(room) : "occupancy";
  const roomShown = (room: number, line: Line) =>
    lineOf(roomLines, room) === line;
  /** Shows the room's line, hiding its other one, or hides it if it is shown. */
  const toggle = (room: number, line: Line) =>
    setRoomLines((lines) =>
      new Map(lines).set(room, lineOf(lines, room) === line ? null : line),
    );
  // Today, unless another range was chosen: a wall screen shows each day in turn.
  const today = useToday();
  const range = parseRange(params.get("range")) ?? presetRange("day", today);
  const setRange = (r: DayRange) =>
    setParams(
      (p) => {
        p.set("range", formatRange(r));
        return p;
      },
      { replace: true },
    );

  const shownInterval = view ?? bounds(range);
  const interval = {
    start: Math.floor(shownInterval.min / 1000),
    end: Math.ceil(shownInterval.max / 1000),
  };
  const occupancy = useOccupancy();
  const timeline = useTimeline(interval);

  return (
    <Row gutter={[12, 12]}>
      <Col xs={24} lg={8}>
        {/* Wide: beside the chart, one below the other; medium: side by side above the chart;
            narrow: one below the other. Side by side, both cards are as high as the higher one. */}
        <Row gutter={[12, 12]} align="stretch">
          <Col xs={24} md={12} lg={24}>
            <OccupancySummary
              totalShown={totalShown}
              onToggleTotal={() => setTotalShown((s) => !s)}
            />
          </Col>
          <Col xs={24} md={12} lg={24}>
            <Card size="small" style={{ height: "100%" }}>
              {occupancy.error && (
                <Alert type="error" title={occupancy.error.message} />
              )}
              <RoomOccupancyTable
                rooms={occupancy.data?.rooms}
                loading={occupancy.isPending}
                isShown={roomShown}
                onToggle={toggle}
              />
            </Card>
          </Col>
        </Row>
      </Col>
      <Col xs={24} lg={16}>
        <TimeChart
          title={axisTitle("Occupancy", timeline.data?.bucket)}
          title2="Entries per day (dashed)"
          range={range}
          onRange={setRange}
          maxDays={MAX_DAYS}
          data={
            timeline.data && chartData(timeline.data, totalShown, roomShown)
          }
          error={timeline.error}
          view={view}
          onView={setView}
        />
      </Col>
    </Row>
  );
}
