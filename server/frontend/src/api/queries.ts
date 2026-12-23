// SPDX-License-Identifier: MPL-2.0
import {
  keepPreviousData,
  MutationCache,
  QueryCache,
  QueryClient,
  useInfiniteQuery,
  useMutation,
  useQuery,
} from "@tanstack/react-query";
import { App } from "antd";
import { useNavigate } from "react-router";
import { ApiError, call, client } from "./client";
import type { components } from "./schema";

/** What a room is saved with. */
export type RoomInput = components["schemas"]["RoomInput"];
/** What a doorway is saved with. */
export type DoorwayInput = components["schemas"]["DoorwayInput"];

/** What a login is sent with. */
export type LoginInput = components["schemas"]["LoginInput"];

/**
 * The query keys; a change of the configuration or a live update invalidates them all. The app
 * login code is not among them: it has its own refresh.
 */
const keys = {
  session: ["session"],
  rooms: ["rooms"],
  doorways: ["doorways"],
  occupancy: ["occupancy"],
  timeline: ["timeline"],
  passages: ["passages"],
  roomOccupancy: ["roomOccupancy"],
};

/** The key of the app login code. */
const appCodeKey = ["appCode"];
/** The wait before asking for a code again after an error (ms). */
const APP_CODE_RETRY = 5_000;

/** Whether a request failed because the session ended (401) or is not allowed (403). */
const refused = (error: unknown) =>
  error instanceof ApiError && (error.status === 401 || error.status === 403);

/** Whether a request failed for want of a session (401). */
export const loggedOut = (error: unknown) =>
  error instanceof ApiError && error.status === 401;

/** Whether the query is the session's. */
const isSession = (queryKey: readonly unknown[]) =>
  queryKey[0] === keys.session[0];

/**
 * The query client; refused requests are not retried. A request refused for want of a session
 * while logged in (the session expired, or was ended by a new password) checks the session again;
 * the session's 401 then drops its data, which shows the login page. Logged out, a 401 (a failed
 * login) changes nothing, so the login page keeps its message.
 */
export const queryClient: QueryClient = new QueryClient({
  queryCache: new QueryCache({
    onError: (error, query) => {
      if (!loggedOut(error)) return;
      if (!isSession(query.queryKey)) checkSession();
      else if (query.state.data !== undefined)
        queryClient.resetQueries({ queryKey: keys.session });
    },
  }),
  mutationCache: new MutationCache({
    onError: (error) => {
      if (loggedOut(error)) checkSession();
    },
  }),
  defaultOptions: {
    queries: { retry: (count, error) => count < 1 && !refused(error) },
  },
});

/** Checks the session again, if logged in. */
export function checkSession() {
  if (queryClient.getQueryData(keys.session) !== undefined)
    queryClient.invalidateQueries({ queryKey: keys.session });
}

/** Reloads all data of the shown page. */
export function reloadData() {
  Object.values(keys).forEach((queryKey) =>
    queryClient.invalidateQueries({ queryKey }),
  );
}

/** Replaces the shown app login code. */
export function renewAppCode() {
  queryClient.invalidateQueries({ queryKey: appCodeKey });
}

/**
 * The logged-in user; fails with status 401 without a session. Checked hourly, so a page left
 * open, such as a wall screen, keeps its login: the server renews the session of an open page.
 */
export function useSession() {
  return useQuery({
    queryKey: keys.session,
    queryFn: () => call(client.GET("/api/v1/session")),
    retry: false,
    refetchInterval: 60 * 60 * 1000,
    refetchIntervalInBackground: true,
  });
}

/** Whether the user is an administrator, who alone gets the Configuration pages and links to them. */
export function useAdmin(): boolean {
  return useSession().data?.role === "admin";
}

/** Logs in; the data of any earlier session is dropped, so the pages load it anew. */
export function useLogin() {
  return useMutation({
    mutationFn: (body: LoginInput) =>
      call(client.POST("/api/v1/login", { body })),
    onSuccess: (session) => {
      queryClient.resetQueries({ predicate: (q) => !isSession(q.queryKey) });
      queryClient.setQueryData(keys.session, session);
    },
  });
}

/** Logs out; then drops all loaded data, and the session's 401 shows the login page. */
export function useLogout() {
  return useMutation({
    mutationFn: () => call(client.POST("/api/v1/logout")),
    onSettled: () => queryClient.resetQueries(),
  });
}

/**
 * A one-time code that logs in the Android app, replaced by a new one at `refreshAt` (ms), after
 * half of the time it is valid, so a code just scanned still works, or once a code was used
 * ({@link renewAppCode}). While the page is in the background, it gets no new codes; it gets one
 * when shown again.
 */
export function useAppCode() {
  return useQuery({
    queryKey: appCodeKey,
    queryFn: async () => {
      const { code, valid_seconds } = await call(
        client.POST("/api/v1/app-code"),
      );
      return { code, refreshAt: Date.now() + (valid_seconds * 1000) / 2 };
    },
    refetchInterval: ({ state }) =>
      state.data && !state.error
        ? Math.max(state.data.refreshAt - Date.now(), 1000)
        : APP_CODE_RETRY,
    staleTime: ({ state }) =>
      state.data ? state.data.refreshAt - state.dataUpdatedAt : 0,
    gcTime: 0,
  });
}

/** The rooms, sorted by name. */
export function useRooms() {
  return useQuery({
    queryKey: keys.rooms,
    queryFn: () => call(client.GET("/api/v1/rooms")),
  });
}

/** The doorways with their sensor status. */
export function useDoorways() {
  return useQuery({
    queryKey: keys.doorways,
    queryFn: () => call(client.GET("/api/v1/doorways")),
  });
}

/**
 * The options of a query of raw data loaded page by page, newest first: each page continues before
 * the time `time` of the previous page's last row; an empty page is the last one. A reload
 * recomputes these times from the reloaded pages, so new rows leave no gap between them.
 */
function pages<T>(time: (row: T) => number) {
  return {
    initialPageParam: undefined as number | undefined,
    getNextPageParam: (page: T[]) =>
      page.length ? time(page[page.length - 1]) : undefined,
  };
}

/** The passage intervals of a doorway, newest first, page by page. */
export function usePassages(id: number) {
  return useInfiniteQuery({
    queryKey: [...keys.passages, id],
    queryFn: ({ pageParam: before }) =>
      call(
        client.GET("/api/v1/doorways/{id}/passages", {
          params: { path: { id }, query: { before } },
        }),
      ),
    ...pages((p: { interval_end: number }) => p.interval_end),
  });
}

/** The occupancy values of a room, newest first, page by page. */
export function useRoomOccupancy(id: number) {
  return useInfiniteQuery({
    queryKey: [...keys.roomOccupancy, id],
    queryFn: ({ pageParam: before }) =>
      call(
        client.GET("/api/v1/rooms/{id}/occupancy", {
          params: { path: { id }, query: { before } },
        }),
      ),
    ...pages((o: { timestamp: number }) => o.timestamp),
  });
}

/** The current occupancy and entries today. */
export function useOccupancy() {
  return useQuery({
    queryKey: keys.occupancy,
    queryFn: () => call(client.GET("/api/v1/occupancy")),
  });
}

/** The timeline of an interval (Unix times); the previous one is kept while it loads. */
export function useTimeline(interval: { start: number; end: number }) {
  return useQuery({
    queryKey: [...keys.timeline, interval.start, interval.end],
    queryFn: () =>
      call(client.GET("/api/v1/timeline", { params: { query: interval } })),
    placeholderData: keepPreviousData,
  });
}

/**
 * The options of a mutation that changes the configuration: on success, it reloads all data and
 * goes to `returnTo`; on failure, it shows the server's message.
 */
function useChange(returnTo: string) {
  const { message } = App.useApp();
  const navigate = useNavigate();
  return {
    onSuccess: () => {
      reloadData();
      navigate(returnTo);
    },
    onError: (e: Error) => message.error(e.message),
  };
}

/** Saves the room `id`, or creates one without an `id`; then goes to `returnTo`. */
export function useSaveRoom(id: number | undefined, returnTo: string) {
  return useMutation({
    mutationFn: (body: RoomInput) =>
      id === undefined
        ? call(client.POST("/api/v1/rooms", { body }))
        : call(
            client.PUT("/api/v1/rooms/{id}", {
              params: { path: { id } },
              body,
            }),
          ),
    ...useChange(returnTo),
  });
}

/** Deletes a room; then goes to `returnTo`. */
export function useDeleteRoom(returnTo: string) {
  return useMutation({
    mutationFn: (id: number) =>
      call(client.DELETE("/api/v1/rooms/{id}", { params: { path: { id } } })),
    ...useChange(returnTo),
  });
}

/** Saves the doorway `id`, or creates one without an `id`; then goes to `returnTo`. */
export function useSaveDoorway(id: number | undefined, returnTo: string) {
  return useMutation({
    mutationFn: (body: DoorwayInput) =>
      id === undefined
        ? call(client.POST("/api/v1/doorways", { body }))
        : call(
            client.PUT("/api/v1/doorways/{id}", {
              params: { path: { id } },
              body,
            }),
          ),
    ...useChange(returnTo),
  });
}

/** Deletes a doorway; then goes to `returnTo`. */
export function useDeleteDoorway(returnTo: string) {
  return useMutation({
    mutationFn: (id: number) =>
      call(
        client.DELETE("/api/v1/doorways/{id}", { params: { path: { id } } }),
      ),
    ...useChange(returnTo),
  });
}
