// SPDX-License-Identifier: MPL-2.0
import { useEffect, useRef } from "react";
import { Alert, Layout, Spin, Typography } from "antd";
import { AndroidOutlined, GithubOutlined } from "@ant-design/icons";
import { Outlet, useLinkClickHandler } from "react-router";
import dayjs from "dayjs";
import { useLiveUpdates } from "./api/live";
import { loggedOut, useAdmin, useSession } from "./api/queries";
import Login from "./pages/Login";

/** The project's source code and documentation. */
const REPOSITORY = "https://github.com/gotthardp/entrylens";

/** The page that sets up a phone with the Android app. */
const APP_PAGE = "/admin/app";

/** A time of the warning box: "14:05" today, otherwise with the date. */
function since(time: Date) {
  const t = dayjs(time);
  return t.isSame(dayjs(), "day") ? t.format("HH:mm") : t.format("D MMM HH:mm");
}

/**
 * The page, without a header or a menu, and a footer with the user's name and the project's
 * references (and the Android app, for administrators); its data is updated live, and a red box
 * warns while it cannot be. Without a session, the login page instead, at any address (logging
 * out is on the Monitoring page). After an upgrade of the server, the page reloads itself.
 */
export default function AppLayout() {
  const session = useSession();
  const notUpdatedSince = useLiveUpdates(!!session.data);
  const openAppPage = useLinkClickHandler<HTMLElement>(APP_PAGE);
  const admin = useAdmin();

  // The server's version when the page was loaded: another one means a new frontend too.
  const version = useRef<string>(undefined);
  const current = session.data?.version;
  useEffect(() => {
    if (!current) return;
    if (version.current && version.current !== current)
      window.location.reload();
    version.current = current;
  }, [current]);

  let content;
  if (session.data) content = <Outlet />;
  else if (loggedOut(session.error)) content = <Login />;
  else if (session.error)
    content = <Alert type="error" title={session.error.message} />;
  else content = <Spin />;

  return (
    <Layout style={{ minHeight: "100vh" }}>
      <Layout.Content style={{ padding: 12 }}>
        {notUpdatedSince && (
          <Alert
            type="error"
            showIcon
            style={{ marginBottom: 12 }}
            title={`Not updated since ${since(notUpdatedSince)}: no connection to the server`}
          />
        )}
        {content}
      </Layout.Content>
      {/* Left, in line with the cards' edge, like the rest of the page. */}
      <Layout.Footer style={{ padding: "4px 12px 12px" }}>
        <Typography.Text type="secondary" style={{ fontSize: 12 }}>
          {session.data && <>{session.data.name} · </>}
          Entrylens server {session.data?.version}, licensed under the{" "}
          <Typography.Link
            href="https://mozilla.org/MPL/2.0/"
            target="_blank"
            style={{ fontSize: 12 }}
          >
            MPL 2.0
          </Typography.Link>{" "}
          ·{" "}
          <Typography.Link
            href={REPOSITORY}
            target="_blank"
            style={{ fontSize: 12 }}
          >
            <GithubOutlined /> GitHub
          </Typography.Link>
          {admin && (
            <>
              {" "}
              ·{" "}
              <Typography.Link
                href={APP_PAGE}
                onClick={openAppPage}
                style={{ fontSize: 12 }}
              >
                <AndroidOutlined /> Android app
              </Typography.Link>
            </>
          )}
        </Typography.Text>
      </Layout.Footer>
    </Layout>
  );
}
