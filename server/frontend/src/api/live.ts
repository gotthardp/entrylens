// SPDX-License-Identifier: MPL-2.0
import dayjs from "dayjs";
import { useEffect, useState } from "react";
import { checkSession, reloadData, renewAppCode } from "./queries";

/** The server sends a `ping` event every 15 s; a stream silent for longer is lost. */
export const PING_TIMEOUT = 40_000;
/** How long the connection may be lost before the page warns that its data is not updated. */
export const WARNING_DELAY = 10_000;
/** The first and the longest wait before connecting again, after the server refused. */
export const RETRY_FIRST = 5_000;
export const RETRY_LONGEST = 60_000;

interface Handlers {
  /** The data may have changed: reported by the server, missed while disconnected, or midnight. */
  onChange: () => void;
  /** The app login code was used. */
  onCodeUsed: () => void;
  /** The server refused the connection, perhaps as the session ended. */
  onRefused: () => void;
  /** Since when the data has not been updated; `undefined` once it is again. */
  onStale: (since: Date | undefined) => void;
}

/** Follows the server's event stream, over lost connections too; returns what ends it. */
export function followEvents(handlers: Handlers): () => void {
  let source: EventSource | undefined;
  let connected = false; // ever, so a reconnection reloads
  let lostAt: Date | undefined;
  let retryDelay = RETRY_FIRST;
  let retry: ReturnType<typeof setTimeout> | undefined;
  let watchdog: ReturnType<typeof setTimeout> | undefined;
  let warning: ReturnType<typeof setTimeout> | undefined;
  let midnight: ReturnType<typeof setTimeout> | undefined;

  // The values were current until the connection was lost.
  const lost = () => {
    if (lostAt) return;
    lostAt = new Date();
    const since = lostAt;
    warning = setTimeout(() => handlers.onStale(since), WARNING_DELAY);
  };
  const alive = () => {
    clearTimeout(watchdog);
    watchdog = setTimeout(() => {
      // A network drop may leave the stream open but silent: connect anew.
      lost();
      source?.close();
      connect();
    }, PING_TIMEOUT);
  };
  const connect = () => {
    source = new EventSource("/api/v1/events");
    alive();
    source.onmessage = () => {
      alive();
      handlers.onChange();
    };
    source.addEventListener("ping", alive);
    source.addEventListener("code-used", () => {
      alive();
      handlers.onCodeUsed();
    });
    source.onopen = () => {
      alive();
      retryDelay = RETRY_FIRST;
      lostAt = undefined;
      clearTimeout(warning);
      handlers.onStale(undefined);
      // Changes may have been missed meanwhile; the server may have been upgraded, which the
      // session's version tells.
      if (connected) handlers.onChange();
      connected = true;
    };
    source.onerror = () => {
      lost();
      // The browser reconnects by itself after a network error, but not after an error
      // response (e.g. from the reverse proxy while the server restarts, or a 401 after the
      // session ended, which the session's check then shows as the login page).
      if (source?.readyState === EventSource.CLOSED) {
        handlers.onRefused();
        clearTimeout(watchdog);
        retry = setTimeout(connect, retryDelay);
        retryDelay = Math.min(retryDelay * 2, RETRY_LONGEST);
      }
    };
  };
  // The day's values start anew at midnight.
  const atMidnight = () => {
    const next = dayjs().add(1, "day").startOf("day");
    midnight = setTimeout(
      () => {
        handlers.onChange();
        atMidnight();
      },
      next.diff(dayjs()) + 1000,
    );
  };
  connect();
  atMidnight();
  return () => {
    source?.close();
    [retry, watchdog, warning, midnight].forEach(clearTimeout);
  };
}

/**
 * Keeps the data of the shown page current while `enabled` (logged in). Returns since when it has
 * not been updated, while the server cannot be reached (after a few seconds, so a quick restart
 * shows no warning); `undefined` while it can.
 */
export function useLiveUpdates(enabled: boolean): Date | undefined {
  const [notUpdatedSince, setNotUpdatedSince] = useState<Date>();
  useEffect(() => {
    if (!enabled) return;
    const end = followEvents({
      onChange: reloadData,
      onCodeUsed: renewAppCode,
      onRefused: checkSession,
      onStale: setNotUpdatedSince,
    });
    return () => {
      end();
      setNotUpdatedSince(undefined);
    };
  }, [enabled]);
  return notUpdatedSince;
}
