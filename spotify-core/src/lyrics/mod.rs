//! lyrics timed by the word, from wherever has them, ported from spotifast.
//!
//! spotify's own color-lyrics only time lines. other catalogs time every word
//! for much of the same music: spicy lyrics (on the user's own key),
//! binilyrics, musixmatch and unison, then netease and kugou. every one is
//! asked with only the track, never anything about the account. the best
//! answer wins: timed by the word, then by the line (spotify's first), then
//! untimed text. every answer is cached by the track, "none" included.

use std::path::{Path, PathBuf};
use std::time::Duration;

use serde::{Deserialize, Serialize};
use sha1::{Digest, Sha1};

mod pieces;
pub mod sources;
pub mod spicy;
mod ttml;

/// lyrics do not change; a cached answer is good for this long.
const CACHE_LIFETIME: Duration = Duration::from_secs(30 * 24 * 60 * 60);
/// a cached "none" is good for this long: someone may sync it yet.
const NONE_LIFETIME: Duration = Duration::from_secs(7 * 24 * 60 * 60);
/// a pause in the singing this long is an instrumental break, with three
/// dots in its place, as in apple music.
pub const BREAK_MIN_MS: u32 = 7000;

/// the track the lyrics are looked up by.
#[derive(Clone, Debug, Default, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "camelCase", default)]
pub struct Query {
    pub artist: String,
    pub title: String,
    pub album: String,
    pub duration_ms: u32,
}

/// a word, or a syllable of one, with when it is sung.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct Word {
    pub text: String,
    pub at_ms: u32,
    pub end_ms: u32,
    /// a syllable that runs on from the one before it, with no space between.
    #[serde(default, skip_serializing_if = "std::ops::Not::not")]
    pub joined: bool,
}

/// `words` as they read in a line: a space before each, unless it is joined
/// to the one before.
pub fn words_text(words: &[Word]) -> String {
    let mut text = String::new();
    for (index, word) in words.iter().enumerate() {
        if index > 0 && !word.joined {
            text.push(' ');
        }
        text.push_str(&word.text);
    }
    text
}

#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct Line {
    /// when the line starts; `None` in lyrics that carry no timing.
    pub at_ms: Option<u32>,
    pub text: String,
    /// the line word by word, when the source times each one. `text` is then
    /// exactly [`words_text`] of these.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub words: Vec<Word>,
    /// backing vocals sung along with the line, word by word.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub backing: Vec<Word>,
}

/// who to name under the lyrics, and their pages.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct Credit {
    pub text: String,
    /// a label and the address it opens.
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub links: Vec<(String, String)>,
}

#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct Lyrics {
    pub lines: Vec<Line>,
    pub synced: bool,
    /// the catalog knows there are no words.
    pub instrumental: bool,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub credit: Option<Credit>,
}

impl Lyrics {
    /// some line is timed word by word.
    pub fn word_timed(&self) -> bool {
        self.synced && self.lines.iter().any(|line| !line.words.is_empty())
    }

    /// the lyrics with an empty line, an instrumental break, wherever the
    /// singing pauses for [`BREAK_MIN_MS`] or more: before the first line,
    /// and between two lines whose words say when the first one ends. a line
    /// timed only by its start says nothing of its end, so lines timed that
    /// way get breaks only where the source wrote them.
    pub fn with_breaks(mut self) -> Self {
        if !self.synced || self.lines.is_empty() {
            return self;
        }
        let mut lines = Vec::with_capacity(self.lines.len() + 4);
        let mut sung_until = Some(0);
        for line in std::mem::take(&mut self.lines) {
            let empty = line.text.trim().is_empty();
            if let (Some(until), Some(at)) = (sung_until, line.at_ms)
                && !empty
                && at.saturating_sub(until) >= BREAK_MIN_MS
                && lines
                    .last()
                    .is_none_or(|last: &Line| !last.text.trim().is_empty())
            {
                lines.push(Line {
                    at_ms: Some(until),
                    ..Line::default()
                });
            }
            sung_until = if empty {
                None
            } else {
                line.words
                    .iter()
                    .chain(&line.backing)
                    .map(|word| word.end_ms)
                    .max()
            };
            // an empty line right after another adds nothing.
            if empty
                && lines
                    .last()
                    .is_some_and(|last: &Line| last.text.trim().is_empty())
            {
                continue;
            }
            lines.push(line);
        }
        // an empty line at the very end has no next line to wait for.
        while lines.last().is_some_and(|last| last.text.trim().is_empty()) {
            lines.pop();
        }
        self.lines = lines;
        self
    }
}

/// spotify's color-lyrics, as librespot reads them.
pub fn from_spotify(lyrics: librespot::metadata::Lyrics) -> Option<Lyrics> {
    use librespot::metadata::lyrics::SyncType;
    let synced = matches!(lyrics.lyrics.sync_type, SyncType::LineSynced);
    let lines: Vec<Line> = lyrics
        .lyrics
        .lines
        .into_iter()
        .filter_map(|line| {
            let mut text = line.words.trim();
            // a note is the band playing on: a break when the lines are
            // timed, nothing when they are not.
            if text == "\u{266a}" {
                text = "";
            }
            if text.is_empty() && !synced {
                return None;
            }
            Some(Line {
                at_ms: synced
                    .then(|| line.start_time_ms.trim().parse().ok())
                    .flatten(),
                text: text.to_owned(),
                ..Line::default()
            })
        })
        .collect();
    if lines.iter().all(|line| line.text.is_empty()) {
        return None;
    }
    let synced = synced && lines.iter().all(|line| line.at_ms.is_some());
    let provider = lyrics.lyrics.provider_display_name.trim().to_owned();
    Some(Lyrics {
        lines,
        synced,
        instrumental: false,
        credit: Some(Credit {
            text: if provider.is_empty() {
                "Spotify".to_owned()
            } else {
                provider
            },
            links: Vec::new(),
        }),
    })
}

// ---- the cache ----

#[derive(Serialize, Deserialize)]
struct Cached {
    found: Option<Lyrics>,
}

/// a key for a track with no spotify id, from what it is looked up by.
pub(crate) fn cache_key(query: &Query) -> String {
    let digest = Sha1::digest(
        format!(
            "{}|{}|{}|{}",
            query.artist.trim().to_lowercase(),
            query.title.trim().to_lowercase(),
            query.album.trim().to_lowercase(),
            query.duration_ms / 1000
        )
        .as_bytes(),
    );
    digest.iter().map(|byte| format!("{byte:02x}")).collect()
}

fn older_than(path: &Path, age: Duration) -> bool {
    std::fs::metadata(path)
        .and_then(|metadata| metadata.modified())
        .ok()
        .and_then(|modified| modified.elapsed().ok())
        .is_none_or(|elapsed| elapsed > age)
}

fn read_cache_contents(path: &Path) -> Option<Option<Lyrics>> {
    let text = std::fs::read_to_string(path).ok()?;
    serde_json::from_str::<Cached>(&text)
        .ok()
        .map(|cached| cached.found)
}

/// the cached answer at `path`, while it is fresh.
pub fn cached(path: &Path) -> Option<Option<Lyrics>> {
    if older_than(path, CACHE_LIFETIME) {
        return None;
    }
    let answer = read_cache_contents(path)?;
    if answer.is_none() && older_than(path, NONE_LIFETIME) {
        return None;
    }
    Some(answer)
}

/// remember an answer at `path`, `None` included.
pub fn store(path: &Path, found: &Option<Lyrics>) {
    if let Some(parent) = path.parent() {
        let _ = std::fs::create_dir_all(parent);
    }
    if let Ok(text) = serde_json::to_string(&Cached {
        found: found.clone(),
    }) {
        let _ = std::fs::write(path, text);
    }
}

/// a previously found transcription still helps during an outage. an old
/// "none" must never turn a failed request into "no lyrics".
pub fn previously_found(path: &Path) -> Option<Lyrics> {
    read_cache_contents(path).flatten()
}

// ---- asking every source ----

/// what the front end asks for: the track, where to cache, and the user's
/// spicy lyrics key if one is set.
#[derive(Debug, Default, Deserialize)]
#[serde(rename_all = "camelCase", default)]
pub struct Request {
    pub uri: String,
    #[serde(flatten)]
    pub query: Query,
    pub cache_dir: PathBuf,
    pub spicy_key: String,
}

/// the client every source is asked with: proxies as the system has them.
fn client() -> Result<reqwest::Client, String> {
    static CLIENT: std::sync::OnceLock<Result<reqwest::Client, String>> =
        std::sync::OnceLock::new();
    CLIENT
        .get_or_init(|| {
            reqwest::Client::builder()
                .user_agent(concat!("swiftify/", env!("CARGO_PKG_VERSION")))
                .connect_timeout(Duration::from_secs(6))
                .build()
                .map_err(|error| format!("cannot make an http client: {error}"))
        })
        .clone()
}

type Asked = tokio::task::JoinHandle<Option<Lyrics>>;

/// asks every source for the track and keeps the best answer: lyrics timed by
/// the word from whichever source has them, in the order below, then lyrics
/// timed by the line, spotify's first, then untimed text. the sources are
/// asked at once; the two chinese catalogs only when no other times the
/// words. `spotify` and `isrc` are spotify's own lyrics and the recording's
/// isrc, asked for alongside.
pub async fn gather(
    request: Request,
    spotify: Option<Asked>,
    isrc: Option<tokio::task::JoinHandle<Option<String>>>,
) -> Option<Lyrics> {
    use sources::Source;

    let spotify_lyrics = async move {
        match spotify {
            Some(spotify) => spotify.await.ok().flatten(),
            None => None,
        }
    };
    let http = match client() {
        Ok(http) => http,
        Err(error) => {
            log::warn!("{error}");
            return spotify_lyrics.await;
        }
    };
    let spotify_lyrics = tokio::spawn(spotify_lyrics);
    let spotify_id = request
        .uri
        .strip_prefix("spotify:track:")
        .filter(|id| id.len() == 22 && id.chars().all(|c| c.is_ascii_alphanumeric()))
        .map(str::to_owned);
    let id = spotify_id
        .clone()
        .unwrap_or_else(|| cache_key(&request.query));
    let isrc = tokio::spawn(async move {
        match isrc {
            Some(isrc) => isrc.await.ok().flatten(),
            None => None,
        }
    });
    let isrc = std::sync::Arc::new(tokio::sync::Mutex::new(Some(isrc)));
    let cache_dir = request.cache_dir.clone();
    let query = request.query.clone();
    let ask = |source: Source| -> Asked {
        let (http, cache_dir, id, spotify_id, query, isrc) = (
            http.clone(),
            cache_dir.clone(),
            id.clone(),
            spotify_id.clone(),
            query.clone(),
            isrc.clone(),
        );
        tokio::spawn(async move {
            let isrc = if source == Source::BiniLyrics {
                match isrc.lock().await.take() {
                    Some(isrc) => isrc.await.ok().flatten(),
                    None => None,
                }
            } else {
                None
            };
            sources::fetch(
                source,
                &http,
                &cache_dir,
                &id,
                spotify_id.as_deref(),
                &query,
                isrc.as_deref(),
            )
            .await
            .unwrap_or_else(|error| {
                log::debug!("{} lyrics unavailable: {error:#}", source.name());
                None
            })
        })
    };
    let spicy_key = Some(request.spicy_key.trim().to_owned())
        .filter(|key| spicy::key_problem(key).is_none());
    let spicy: Option<Asked> = spicy_key.map(|key| {
        let (http, cache_dir, uri) = (http.clone(), cache_dir.clone(), request.uri.clone());
        tokio::spawn(async move {
            spicy::fetch(&http, &cache_dir, &uri, &key)
                .await
                .unwrap_or_else(|error| {
                    log::debug!("spicy lyrics unavailable: {error:#}");
                    None
                })
        })
    });
    // in the order their word timing is preferred.
    let mut asked: Vec<Asked> = spicy.into_iter().collect();
    asked.extend([Source::BiniLyrics, Source::Musixmatch, Source::Unison].map(ask));
    let mut answers = Vec::new();
    let mut waiting = asked.into_iter();
    while let Some(next) = waiting.next() {
        let answer = next.await.ok().flatten();
        if answer.as_ref().is_some_and(Lyrics::word_timed) {
            waiting.for_each(|rest| rest.abort());
            spotify_lyrics.abort();
            return answer;
        }
        answers.extend(answer);
    }
    for next in [Source::NetEase, Source::KuGou].map(ask) {
        let answer = next.await.ok().flatten();
        if answer.as_ref().is_some_and(Lyrics::word_timed) {
            spotify_lyrics.abort();
            return answer;
        }
        answers.extend(answer);
    }
    let spotify = spotify_lyrics.await.ok().flatten();
    let line_timed = |found: &&Lyrics| found.synced && !found.instrumental;
    if let Some(found) = spotify.iter().chain(&answers).find(line_timed) {
        return Some(found.clone());
    }
    spotify.into_iter().chain(answers).next()
}

// ---- what the front end reads ----

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct WordPayload<'a> {
    text: &'a str,
    start_time_ms: u32,
    end_time_ms: u32,
    joined: bool,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct LinePayload<'a> {
    start_time_ms: u32,
    end_time_ms: u32,
    words: &'a str,
    syllables: Vec<WordPayload<'a>>,
    backing: Vec<WordPayload<'a>>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct Payload<'a> {
    provider: &'a str,
    sync_type: &'static str,
    word_synced: bool,
    links: Vec<[&'a str; 2]>,
    lines: Vec<LinePayload<'a>>,
}

fn words_payload(words: &[Word]) -> Vec<WordPayload<'_>> {
    words
        .iter()
        .map(|word| WordPayload {
            text: &word.text,
            start_time_ms: word.at_ms,
            end_time_ms: word.end_ms,
            joined: word.joined,
        })
        .collect()
}

/// `lyrics` as json shaped like spotify's color-lyrics, which the front end
/// already reads, with each line's words and backing vocals added.
pub fn to_json(lyrics: &Lyrics) -> Result<String, String> {
    let lines = &lyrics.lines;
    let payload = Payload {
        provider: lyrics
            .credit
            .as_ref()
            .map_or("", |credit| credit.text.as_str()),
        sync_type: if lyrics.synced { "lineSynced" } else { "unsynced" },
        word_synced: lyrics.word_timed(),
        links: lyrics
            .credit
            .iter()
            .flat_map(|credit| &credit.links)
            .map(|(label, url)| [label.as_str(), url.as_str()])
            .collect(),
        lines: lines
            .iter()
            .enumerate()
            .map(|(index, line)| {
                let start = line.at_ms.unwrap_or(0);
                // a line lasts until its last word ends, or else until the
                // next line starts
                let sung_until = line
                    .words
                    .iter()
                    .chain(&line.backing)
                    .map(|word| word.end_ms)
                    .max();
                let next = lines[index + 1..].iter().find_map(|line| line.at_ms);
                let end = sung_until
                    .or(next)
                    .unwrap_or(start.saturating_add(5000))
                    .max(start);
                LinePayload {
                    start_time_ms: start,
                    end_time_ms: end,
                    words: &line.text,
                    syllables: words_payload(&line.words),
                    backing: words_payload(&line.backing),
                }
            })
            .collect(),
    };
    serde_json::to_string(&payload).map_err(|error| format!("failed to encode lyrics: {error}"))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sung(at_ms: u32, end_ms: u32, text: &str) -> Line {
        Line {
            at_ms: Some(at_ms),
            text: text.into(),
            words: vec![Word {
                text: text.into(),
                at_ms,
                end_ms,
                joined: false,
            }],
            backing: Vec::new(),
        }
    }

    /// long pauses in word timed lyrics, and the intro, become breaks that
    /// last until the next line; short ones and line timed gaps do not.
    #[test]
    fn long_pauses_become_breaks() {
        let lyrics = Lyrics {
            lines: vec![
                sung(9_000, 10_000, "one"),
                sung(12_000, 13_000, "two"),
                sung(25_000, 26_000, "three"),
                Line {
                    at_ms: Some(30_000),
                    ..Line::default()
                },
            ],
            synced: true,
            ..Lyrics::default()
        }
        .with_breaks();
        let texts: Vec<_> = lyrics.lines.iter().map(|line| line.text.as_str()).collect();
        assert_eq!(texts, ["", "one", "two", "", "three"]);
        assert_eq!(lyrics.lines[3].at_ms, Some(13_000));
    }

    #[test]
    fn the_payload_carries_the_words() {
        let lyrics = Lyrics {
            lines: vec![sung(1_000, 2_000, "hi"), sung(3_000, 4_000, "there")],
            synced: true,
            credit: Some(Credit {
                text: "Somebody".into(),
                links: vec![("Maker: a".into(), "https://a".into())],
            }),
            ..Lyrics::default()
        };
        let json: serde_json::Value = serde_json::from_str(&to_json(&lyrics).unwrap()).unwrap();
        assert_eq!(json["provider"], "Somebody");
        assert_eq!(json["syncType"], "lineSynced");
        assert_eq!(json["wordSynced"], true);
        assert_eq!(json["lines"][0]["endTimeMs"], 2000);
        assert_eq!(json["lines"][1]["syllables"][0]["text"], "there");
        assert_eq!(json["links"][0][1], "https://a");
    }
}
