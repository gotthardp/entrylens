// SPDX-License-Identifier: MPL-2.0
import { Navigate, Outlet } from "react-router";
import { useAdmin } from "../api/queries";

/**
 * The Configuration pages (`/admin`), for administrators only; a viewer goes to the Monitoring
 * page instead, also after logging in at such an address. This only spares a viewer pages that
 * would fail: the server refuses them the data and every change.
 */
export default function RequireAdmin() {
  return useAdmin() ? <Outlet /> : <Navigate to="/" replace />;
}
