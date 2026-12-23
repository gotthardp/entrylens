// SPDX-License-Identifier: MPL-2.0
import { useState } from "react";
import {
  Alert,
  Button,
  Card,
  Flex,
  QRCode,
  Statistic,
  Steps,
  Typography,
} from "antd";
import { useAppCode } from "../api/queries";
import BackTitle from "../components/BackTitle";
import { siteName } from "../site";

/** The latest Android app, in the download area that the reverse proxy serves. */
const APP_DOWNLOAD = "/app/entrylens.apk";

/** What the QR code holds (android DESIGN.md Section 3.1.1); `entrylens` is the format's version. */
const qrText = (code: string) =>
  JSON.stringify({
    entrylens: 1,
    site: siteName,
    server: window.location.origin,
    code,
  });

/**
 * The QR code that pairs the app with this server and logs it in, with the time until a new one
 * replaces it. Without a new one, e.g. while the server cannot be reached, it is covered.
 */
function LoginCode() {
  const { data, error, refetch } = useAppCode();
  let status: "active" | "loading" | "expired" = "active";
  if (error) status = "expired";
  else if (!data) status = "loading";
  return (
    <Flex vertical align="start" gap="small">
      {error && <Alert type="error" title={error.message} />}
      <Flex align="start" gap="large">
        <QRCode
          // Shown only covered without a code; a QR code cannot be empty.
          value={data ? qrText(data.code) : "-"}
          size={195}
          marginSize={2}
          status={status}
          onRefresh={() => refetch()}
        />
        {data && !error && (
          <Statistic.Timer
            type="countdown"
            title="New code in"
            value={data.refreshAt}
            format="m:ss"
          />
        )}
      </Flex>
    </Flex>
  );
}

/** How to set up a phone with the Android app, at `/admin/app`. */
export default function AndroidApp() {
  const [shown, setShown] = useState(false);
  return (
    <Card
      size="small"
      title={
        <BackTitle to="/" label="Back to monitoring">
          Android app
        </BackTitle>
      }
    >
      <Steps
        orientation="vertical"
        items={[
          {
            title: "Install the app",
            status: "process",
            content: (
              <>
                <Typography.Paragraph>
                  Open this address in the phone&apos;s browser. Allow the
                  browser to install apps when the phone asks.
                </Typography.Paragraph>
                <Typography.Link href={APP_DOWNLOAD} copyable>
                  {window.location.origin + APP_DOWNLOAD}
                </Typography.Link>
              </>
            ),
          },
          {
            title: "Connect the app",
            status: "process",
            content: (
              <>
                <Typography.Paragraph>
                  Open the app, tap &quot;Scan the code&quot; and scan this
                  code. It logs the phone in as you.
                </Typography.Paragraph>
                {shown ? (
                  <LoginCode />
                ) : (
                  <Button type="primary" onClick={() => setShown(true)}>
                    Show the code
                  </Button>
                )}
              </>
            ),
          },
          {
            title: "Use the app",
            status: "process",
            content:
              "Hold the phone to a sensor to assign it to its doorway or update its firmware.",
          },
        ]}
      />
    </Card>
  );
}
