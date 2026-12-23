// SPDX-License-Identifier: MPL-2.0
import createClient from "openapi-fetch";
import type { components, paths } from "./schema";

export type Timeline = components["schemas"]["Timeline"];
export type Doorway = components["schemas"]["DoorwayWithStatus"];
export type Room = components["schemas"]["Room"];
export type RoomOccupancy = components["schemas"]["RoomOccupancy"];
export type Role = components["schemas"]["Role"];

export const client = createClient<paths>();

/** A failed request: the server's error message, and the HTTP status. */
export class ApiError extends Error {
  constructor(
    message: string,
    readonly status: number,
  ) {
    super(message);
  }
}

/** Resolves to the response data, or rejects with an {@link ApiError}. */
export async function call<D>(
  request: Promise<{ data?: D; error?: unknown; response: Response }>,
): Promise<D> {
  const { data, error, response } = await request;
  if (error !== undefined || !response.ok) {
    const message = (error as { error?: string } | undefined)?.error;
    throw new ApiError(
      message ?? `${response.status} ${response.statusText}`,
      response.status,
    );
  }
  return data as D;
}
