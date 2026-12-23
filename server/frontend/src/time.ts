// SPDX-License-Identifier: MPL-2.0
import { useEffect, useState } from "react";
import dayjs from "dayjs";
import relativeTime from "dayjs/plugin/relativeTime";

dayjs.extend(relativeTime);

/** How long ago a Unix time was, e.g. "3 minutes ago"; "never" for none. */
export function ago(t: number | null | undefined) {
  return t == null ? "never" : dayjs.unix(t).fromNow();
}

/** A Unix time as local date and time. */
export function exact(t: number | null | undefined) {
  return t == null ? undefined : dayjs.unix(t).format("YYYY-MM-DD HH:mm");
}

/** A Unix time as local date and time with seconds, for raw data. */
export function exactSeconds(t: number) {
  return dayjs.unix(t).format("YYYY-MM-DD HH:mm:ss");
}

/**
 * The start of the local day, a new one at midnight: a page that shows today moves on to the next
 * day by itself.
 */
export function useToday() {
  const [today, setToday] = useState(() => dayjs().startOf("day"));
  useEffect(() => {
    const next = today.add(1, "day");
    const timer = setTimeout(
      () => setToday(dayjs().startOf("day")),
      next.diff(dayjs()) + 1000,
    );
    return () => clearTimeout(timer);
  }, [today]);
  return today;
}

/** Re-renders the component every minute, so that texts like "3 minutes ago" stay current. */
export function useMinuteTick() {
  const [, setMinute] = useState(0);
  useEffect(() => {
    const timer = setInterval(() => setMinute((m) => m + 1), 60_000);
    return () => clearInterval(timer);
  }, []);
}
