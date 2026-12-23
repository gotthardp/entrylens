// SPDX-License-Identifier: MPL-2.0
import { StrictMode } from "react";
import { createRoot } from "react-dom/client";
import { App as AntApp, ConfigProvider } from "antd";
import { QueryClientProvider } from "@tanstack/react-query";
import { createBrowserRouter, RouterProvider } from "react-router";
import AppLayout from "./AppLayout";
import { queryClient } from "./api/queries";
import RequireAdmin from "./components/RequireAdmin";
import AndroidApp from "./pages/AndroidApp";
import Monitoring from "./pages/Monitoring";
import Configuration from "./pages/Configuration";
import RoomDetails from "./pages/RoomDetails";
import DoorwayDetails from "./pages/DoorwayDetails";
import "./main.css";

const router = createBrowserRouter([
  {
    path: "/",
    element: <AppLayout />,
    children: [
      { index: true, element: <Monitoring /> },
      {
        path: "admin",
        element: <RequireAdmin />,
        children: [
          { index: true, element: <Configuration /> },
          { path: "app", element: <AndroidApp /> },
          { path: "rooms/new", element: <RoomDetails /> },
          { path: "rooms/:id", element: <RoomDetails /> },
          { path: "doorways/new", element: <DoorwayDetails /> },
          { path: "doorways/:id", element: <DoorwayDetails /> },
        ],
      },
    ],
  },
]);

createRoot(document.getElementById("root")!).render(
  <StrictMode>
    <ConfigProvider
      theme={{
        // Ant Design's red-6, stronger than the default red-5.
        token: { colorError: "#f5222d" },
        // Denser forms: less space after each field and under its label.
        components: {
          Form: { itemMarginBottom: 12, verticalLabelPadding: "0 0 4px" },
        },
      }}
    >
      <AntApp>
        <QueryClientProvider client={queryClient}>
          <RouterProvider router={router} />
        </QueryClientProvider>
      </AntApp>
    </ConfigProvider>
  </StrictMode>,
);
