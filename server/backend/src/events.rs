// SPDX-License-Identifier: MPL-2.0

//! Live updates of the web pages: a `changed` event, over Server-Sent Events, whenever the data
//! they show changes, and a `code-used` event when an app login code was used.

use std::collections::HashMap;
use std::convert::Infallible;
use std::sync::{Arc, Mutex};

use axum::response::sse::Event;
use futures_util::Stream;
use tokio::sync::broadcast::{self, error::RecvError};

#[derive(Debug, Clone, Copy)]
enum Notice {
    Changed,
    CodeUsed,
    Stop,
}

/// Most streams one login session may have open: a browser's tabs share its session.
const MAX_STREAMS: usize = 16;

/// The streams open per session, by the hash of its token.
type Open = Arc<Mutex<HashMap<[u8; 32], usize>>>;

/// The open event streams, one per web page.
#[derive(Debug, Clone)]
pub struct Events {
    notices: broadcast::Sender<Notice>,
    open: Open,
}

impl Default for Events {
    fn default() -> Self {
        Self {
            // A stream that falls behind receives a `changed` event anyway, so a few suffice.
            notices: broadcast::channel(16).0,
            open: Open::default(),
        }
    }
}

/// Counts a session's stream while it is open.
struct Counted {
    session: [u8; 32],
    open: Open,
}

impl Drop for Counted {
    fn drop(&mut self) {
        let mut open = self.open.lock().unwrap_or_else(|e| e.into_inner());
        if let Some(n) = open.get_mut(&self.session) {
            *n -= 1;
            if *n == 0 {
                open.remove(&self.session);
            }
        }
    }
}

impl Events {
    /// Tells every page that the data changed: a sensor report was stored or the configuration
    /// was edited.
    pub fn changed(&self) {
        // An error only means that no page is open.
        let _ = self.notices.send(Notice::Changed);
    }

    /// Tells every page that an app login code was used, so that one showing it gets a new one.
    pub fn code_used(&self) {
        let _ = self.notices.send(Notice::CodeUsed);
    }

    /// Ends every stream, so that a graceful shutdown need not wait for the pages to close.
    pub fn stop(&self) {
        let _ = self.notices.send(Notice::Stop);
    }

    /// Whether the session `session` (the hash of its token) has a stream open: a page of it is
    /// open.
    pub fn is_open(&self, session: &[u8; 32]) -> bool {
        let open = self.open.lock().unwrap_or_else(|e| e.into_inner());
        open.contains_key(session)
    }

    /// The changes, for a task of the server: see [`Changes`].
    pub fn changes(&self) -> Changes {
        Changes(self.notices.subscribe())
    }

    /// A new stream of the session `session` (the hash of its token): `changed` after every
    /// change and `code-used` after every use of an app login code, until [`stop`](Self::stop);
    /// `None` if the session has [`MAX_STREAMS`] open.
    pub fn stream(
        &self,
        session: [u8; 32],
    ) -> Option<impl Stream<Item = Result<Event, Infallible>> + use<>> {
        {
            let mut open = self.open.lock().unwrap_or_else(|e| e.into_inner());
            let n = open.entry(session).or_default();
            if *n >= MAX_STREAMS {
                return None;
            }
            *n += 1;
        }
        let counted = Counted {
            session,
            open: self.open.clone(),
        };
        let state = (self.notices.subscribe(), counted);
        Some(futures_util::stream::unfold(
            state,
            |(mut notices, counted)| async move {
                match notices.recv().await {
                    // Changes missed by a stream that fell behind are still a change.
                    Ok(Notice::Changed) | Err(RecvError::Lagged(_)) => {
                        // Browsers dispatch no event without data.
                        let event = Event::default().data("changed");
                        Some((Ok(event), (notices, counted)))
                    }
                    Ok(Notice::CodeUsed) => {
                        let event = Event::default().event("code-used").data("code-used");
                        Some((Ok(event), (notices, counted)))
                    }
                    Ok(Notice::Stop) | Err(RecvError::Closed) => None,
                }
            },
        ))
    }
}

/// The changes, for a task of the server, e.g. the alarm check.
pub struct Changes(broadcast::Receiver<Notice>);

impl Changes {
    /// Waits for the next change; `false` once the server stops.
    pub async fn next(&mut self) -> bool {
        loop {
            match self.0.recv().await {
                Ok(Notice::Changed) | Err(RecvError::Lagged(_)) => return true,
                Ok(Notice::CodeUsed) => {}
                Ok(Notice::Stop) | Err(RecvError::Closed) => return false,
            }
        }
    }
}
