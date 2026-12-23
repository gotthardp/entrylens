// SPDX-License-Identifier: MPL-2.0
import { afterEach, beforeEach, expect, test, vi } from "vitest";
import {
  followEvents,
  PING_TIMEOUT,
  RETRY_FIRST,
  RETRY_LONGEST,
  WARNING_DELAY,
} from "./live";

/** The browser's EventSource, driven by the tests. */
class FakeEventSource {
  static readonly CLOSED = 2;
  static all: FakeEventSource[] = [];
  static get last() {
    return FakeEventSource.all[FakeEventSource.all.length - 1];
  }
  readyState = 0;
  onopen?: () => void;
  onmessage?: () => void;
  onerror?: () => void;
  private listeners: Record<string, () => void> = {};

  constructor(readonly url: string) {
    FakeEventSource.all.push(this);
  }
  addEventListener(name: string, listener: () => void) {
    this.listeners[name] = listener;
  }
  close() {
    this.readyState = FakeEventSource.CLOSED;
  }
  open() {
    this.readyState = 1;
    this.onopen?.();
  }
  emit(name: string) {
    this.listeners[name]();
  }
  /** An error response: the browser gives up. */
  refuse() {
    this.close();
    this.onerror?.();
  }
}

const handlers = {
  onChange: vi.fn(),
  onCodeUsed: vi.fn(),
  onRefused: vi.fn(),
  onStale: vi.fn(),
};
let end: () => void;

beforeEach(() => {
  vi.useFakeTimers({ now: new Date("2026-06-10T12:00:00") });
  vi.stubGlobal("EventSource", FakeEventSource);
  FakeEventSource.all = [];
  vi.clearAllMocks();
  end = followEvents(handlers);
});

afterEach(() => {
  end();
  vi.useRealTimers();
  vi.unstubAllGlobals();
});

test("reloads at each change, not at the first connection", () => {
  FakeEventSource.last.open();
  expect(handlers.onChange).not.toHaveBeenCalled();
  FakeEventSource.last.onmessage?.();
  expect(handlers.onChange).toHaveBeenCalledTimes(1);
  FakeEventSource.last.emit("code-used");
  expect(handlers.onCodeUsed).toHaveBeenCalledTimes(1);
  expect(handlers.onChange).toHaveBeenCalledTimes(1);
});

test("warns only when the connection stays lost, and reloads after it", () => {
  const source = FakeEventSource.last;
  source.open();
  handlers.onStale.mockClear();
  // A quick reconnection by the browser itself
  source.onerror?.();
  vi.advanceTimersByTime(WARNING_DELAY - 1);
  source.open();
  vi.advanceTimersByTime(WARNING_DELAY);
  expect(handlers.onStale.mock.calls).toEqual([[undefined]]);
  expect(handlers.onChange).toHaveBeenCalledTimes(1);

  const lost = new Date();
  source.onerror?.();
  vi.advanceTimersByTime(WARNING_DELAY);
  expect(handlers.onStale).toHaveBeenLastCalledWith(lost);
  source.open();
  expect(handlers.onStale).toHaveBeenLastCalledWith(undefined);
  expect(handlers.onChange).toHaveBeenCalledTimes(2);
  expect(FakeEventSource.all).toHaveLength(1);
});

test("connects anew when the stream falls silent", () => {
  FakeEventSource.last.open();
  for (let i = 0; i < 10; i++) {
    vi.advanceTimersByTime(15_000);
    FakeEventSource.last.emit("ping");
  }
  expect(FakeEventSource.all).toHaveLength(1);
  vi.advanceTimersByTime(PING_TIMEOUT);
  expect(FakeEventSource.all).toHaveLength(2);
  expect(FakeEventSource.all[0].readyState).toBe(FakeEventSource.CLOSED);
});

test("waits longer after each refusal, up to a minute", () => {
  let wait = RETRY_FIRST;
  for (let i = 1; i <= 8; i++) {
    FakeEventSource.last.refuse();
    expect(handlers.onRefused).toHaveBeenCalledTimes(i);
    vi.advanceTimersByTime(wait - 1);
    expect(FakeEventSource.all).toHaveLength(i);
    vi.advanceTimersByTime(1);
    expect(FakeEventSource.all).toHaveLength(i + 1);
    wait = Math.min(wait * 2, RETRY_LONGEST);
  }
  // A connection that worked starts again with the short wait
  FakeEventSource.last.open();
  FakeEventSource.last.refuse();
  vi.advanceTimersByTime(RETRY_FIRST);
  expect(FakeEventSource.all).toHaveLength(10);
});

test("reloads after every midnight", () => {
  FakeEventSource.last.open();
  const pings = setInterval(() => FakeEventSource.last.emit("ping"), 15_000);
  vi.advanceTimersByTime(12 * 3600_000);
  expect(handlers.onChange).not.toHaveBeenCalled();
  vi.advanceTimersByTime(1000);
  expect(handlers.onChange).toHaveBeenCalledTimes(1);
  vi.advanceTimersByTime(24 * 3600_000);
  expect(handlers.onChange).toHaveBeenCalledTimes(2);
  clearInterval(pings);
});

test("does nothing more once ended", () => {
  FakeEventSource.last.open();
  FakeEventSource.last.onerror?.();
  end();
  handlers.onStale.mockClear();
  vi.advanceTimersByTime(48 * 3600_000);
  expect(handlers.onStale).not.toHaveBeenCalled();
  expect(handlers.onChange).not.toHaveBeenCalled();
  expect(FakeEventSource.all).toHaveLength(1);
  expect(vi.getTimerCount()).toBe(0);
});
