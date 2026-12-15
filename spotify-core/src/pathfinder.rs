/*
 * Swiftify, a spotify player for desktop
 * Copyright (C) 2026  shred0s
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

//! spotify's own apps read their home and browse pages from pathfinder, a
//! graphql service the web api has no counterpart of. it is asked with the
//! session's login5 token and client token, as the desktop app asks it.
//!
//! pathfinder takes only queries it already knows, named by the sha256 of
//! their text. spotify retires one now and then; then it answers 412, and the
//! query's current hash is read from the web player's own code, as the web
//! player sends it.

use std::{
    collections::HashMap,
    sync::{Mutex, OnceLock},
    time::{Duration, Instant},
};

use librespot::core::Session;
use serde_json::{Value, json};

const ENDPOINT: &str = "https://api-partner.spotify.com/pathfinder/v2/query";
const WEB_PLAYER: &str = "https://open.spotify.com/";
/// how long a request may take
const TIMEOUT: Duration = Duration::from_secs(20);
/// the web player's code isn't read again sooner than this after a look
const DISCOVERY_PAUSE: Duration = Duration::from_secs(10 * 60);

/// a query pathfinder knows
pub struct Operation {
    pub name: &'static str,
    /// the web player's lazily loaded file the query is in, if it isn't in
    /// the main one
    chunk: Option<&'static str>,
    /// its hashes as last seen in the web player, newest first
    known: &'static [&'static str],
}

pub const BROWSE_ALL: Operation = Operation {
    name: "browseAll",
    chunk: Some("xpui-routes-search"),
    known: &["dbd8b55e09a58afc52eab438bc228ba28fd72ac2f2148c6c26354980e4579001"],
};

pub const BROWSE_PAGE: Operation = Operation {
    name: "browsePage",
    chunk: Some("browse-v2"),
    known: &["6725ed9af4252225fb94a93debf333e019889f1e2ee732642a3285d0f342ed2d"],
};

pub const HOME: Operation = Operation {
    name: "home",
    chunk: None,
    known: &["b15801631eddd11480e2ffff75f2e7e68678c3f2fa4e9893829ee6b7dff1ff0b"],
};

/// hashes read from the web player, by query, and when it was last read
struct Discovered {
    hashes: HashMap<String, String>,
    looked: Option<Instant>,
}

fn discovered() -> &'static Mutex<Discovered> {
    static DISCOVERED: OnceLock<Mutex<Discovered>> = OnceLock::new();
    DISCOVERED.get_or_init(|| {
        Mutex::new(Discovered {
            hashes: HashMap::new(),
            looked: None,
        })
    })
}

fn client() -> &'static reqwest::Client {
    static CLIENT: OnceLock<reqwest::Client> = OnceLock::new();
    CLIENT.get_or_init(|| {
        reqwest::Client::builder()
            .timeout(TIMEOUT)
            .build()
            .unwrap_or_default()
    })
}

/// what a query asked with one hash came to
enum Answer {
    Data(Value),
    /// pathfinder no longer knows the hash
    Retired,
}

/// asks pathfinder `operation` with `variables`, its titles in `locale`
/// (an Accept-Language value, empty for the account's own)
pub async fn query(
    session: &Session,
    operation: &Operation,
    variables: Value,
    locale: &str,
) -> Result<Value, String> {
    let token = session
        .login5()
        .auth_token()
        .await
        .map_err(|error| format!("Spotify would not give a token: {error}"))?
        .access_token;
    let client_token = session
        .spclient()
        .client_token()
        .await
        .map_err(|error| format!("Spotify would not give a client token: {error}"))?;
    let ask = |hash: String| {
        let variables = variables.clone();
        let token = token.clone();
        let client_token = client_token.clone();
        async move {
            ask(
                operation.name,
                &hash,
                variables,
                &token,
                &client_token,
                locale,
            )
            .await
        }
    };

    let remembered = discovered()
        .lock()
        .map_err(|_| "pathfinder state poisoned".to_owned())?
        .hashes
        .get(operation.name)
        .cloned();
    let mut tried = Vec::new();
    for hash in remembered
        .into_iter()
        .chain(operation.known.iter().map(|hash| (*hash).to_owned()))
    {
        if tried.contains(&hash) {
            continue;
        }
        if let Answer::Data(data) = ask(hash.clone()).await? {
            return Ok(data);
        }
        tried.push(hash);
    }
    // every hash known is retired: the web player has the current one
    if let Some(hash) = discover(operation).await?
        && !tried.contains(&hash)
        && let Answer::Data(data) = ask(hash).await?
    {
        return Ok(data);
    }
    Err(format!(
        "Spotify no longer answers its {} query the way Swiftify asks it",
        operation.name
    ))
}

async fn ask(
    name: &str,
    hash: &str,
    variables: Value,
    token: &str,
    client_token: &str,
    locale: &str,
) -> Result<Answer, String> {
    let body = json!({
        "operationName": name,
        "variables": variables,
        "extensions": {"persistedQuery": {"version": 1, "sha256Hash": hash}},
    });
    let mut request = client()
        .post(ENDPOINT)
        .bearer_auth(token)
        .header("client-token", client_token)
        .header("app-platform", "WebPlayer")
        .header("Accept", "application/json")
        .json(&body);
    if !locale.is_empty() {
        request = request.header("Accept-Language", locale);
    }
    let response = request
        .send()
        .await
        .map_err(|error| format!("Spotify couldn't be reached: {error}"))?;
    let status = response.status();
    let text = response
        .text()
        .await
        .map_err(|error| format!("Spotify's answer broke off: {error}"))?;
    if status == reqwest::StatusCode::PRECONDITION_FAILED || is_unknown_query(&text) {
        return Ok(Answer::Retired);
    }
    if status == reqwest::StatusCode::TOO_MANY_REQUESTS {
        return Err("Spotify asks to wait a little before asking again".to_owned());
    }
    if !status.is_success() {
        return Err(format!("Spotify answered {name} with {status}"));
    }
    let value: Value = serde_json::from_str(&text)
        .map_err(|error| format!("Spotify's answer couldn't be read: {error}"))?;
    if value.get("data").is_none_or(Value::is_null) {
        let message = value
            .pointer("/errors/0/message")
            .and_then(Value::as_str)
            .unwrap_or("no data");
        return Err(format!(
            "Spotify answered {name} without its data: {message}"
        ));
    }
    Ok(Answer::Data(value))
}

/// graphql servers that keep persisted queries name an unknown one so
fn is_unknown_query(text: &str) -> bool {
    text.contains("PersistedQueryNotFound") || text.contains("Invalid query hash")
}

/// reads `operation`'s current hash from the web player's code, and keeps
/// it, and those of the other queries found beside it, for later
async fn discover(operation: &Operation) -> Result<Option<String>, String> {
    {
        let mut state = discovered()
            .lock()
            .map_err(|_| "pathfinder state poisoned".to_owned())?;
        if state
            .looked
            .is_some_and(|looked| looked.elapsed() < DISCOVERY_PAUSE)
        {
            return Ok(state.hashes.get(operation.name).cloned());
        }
        state.looked = Some(Instant::now());
    }
    let page = fetch(WEB_PLAYER).await?;
    let Some(main_url) = web_player_script(&page) else {
        return Ok(None);
    };
    let main = fetch(&main_url).await?;
    let mut found = operation_hashes(&main);
    if let Some(chunk) = operation.chunk
        && let Some(url) = chunk_url(&main, &main_url, chunk)
    {
        found.extend(operation_hashes(&fetch(&url).await?));
    }
    let mut state = discovered()
        .lock()
        .map_err(|_| "pathfinder state poisoned".to_owned())?;
    state.hashes.extend(found);
    Ok(state.hashes.get(operation.name).cloned())
}

/// a desktop browser's, which open.spotify.com answers with the desktop
/// web player rather than the mobile one
const BROWSER: &str = "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";

async fn fetch(url: &str) -> Result<String, String> {
    client()
        .get(url)
        .header(reqwest::header::USER_AGENT, BROWSER)
        .send()
        .await
        .and_then(reqwest::Response::error_for_status)
        .map_err(|error| format!("the web player couldn't be read: {error}"))?
        .text()
        .await
        .map_err(|error| format!("the web player couldn't be read: {error}"))
}

/// the web player's main script, as the page names it
fn web_player_script(page: &str) -> Option<String> {
    const PREFIX: &str = "https://open.spotifycdn.com/cdn/build/web-player/web-player.";
    page.match_indices(PREFIX).find_map(|(at, _)| {
        let rest = &page[at + PREFIX.len()..];
        let hash_length = rest.find(|c: char| !c.is_ascii_hexdigit())?;
        (hash_length > 0 && rest[hash_length..].starts_with(".js\""))
            .then(|| page[at..at + PREFIX.len() + hash_length + 3].to_owned())
    })
}

/// every `"name","query","hash"` (or mutation) the code names
fn operation_hashes(code: &str) -> HashMap<String, String> {
    let mut found = HashMap::new();
    for kind in ["\",\"query\",\"", "\",\"mutation\",\""] {
        let mut rest = code;
        while let Some(at) = rest.find(kind) {
            let before = &rest[..at];
            let after = &rest[at + kind.len()..];
            rest = after;
            let Some(name_start) = before.rfind('"') else {
                continue;
            };
            let name = &before[name_start + 1..];
            let hash = after.get(..64).unwrap_or_default();
            let named =
                !name.is_empty() && name.chars().all(|c| c.is_ascii_alphanumeric() || c == '_');
            if named && hash.len() == 64 && hash.chars().all(|c| c.is_ascii_hexdigit()) {
                found.insert(name.to_owned(), hash.to_owned());
            }
        }
    }
    found
}

/// the url of the web player's lazily loaded `chunk`. webpack names each by
/// a number in one table (`1872:"xpui-routes-playlist"`) and gives its
/// content hash under the same number in another (`1872:"a1b2c3d4"`)
fn chunk_url(main: &str, main_url: &str, chunk: &str) -> Option<String> {
    let quoted = format!(":\"{chunk}\"");
    let mut rest = main;
    while let Some(at) = rest.find(&quoted) {
        let before = &rest[..at];
        rest = &rest[at + quoted.len()..];
        let digits: String = before
            .chars()
            .rev()
            .take_while(char::is_ascii_digit)
            .collect::<Vec<_>>()
            .into_iter()
            .rev()
            .collect();
        if digits.is_empty() {
            continue;
        }
        if let Some(hash) = chunk_hash(main, &digits) {
            let base = &main_url[..main_url.rfind('/')? + 1];
            return Some(format!("{base}{chunk}.{hash}.js"));
        }
    }
    None
}

/// the content hash webpack keeps under chunk number `id`
fn chunk_hash(main: &str, id: &str) -> Option<String> {
    let key = format!("{id}:\"");
    let mut rest = main;
    while let Some(at) = rest.find(&key) {
        let boundary = rest[..at].chars().last();
        let after = &rest[at + key.len()..];
        rest = after;
        if !matches!(boundary, Some(',' | '{')) {
            continue;
        }
        let value = &after[..after.find('"')?];
        if (6..=20).contains(&value.len()) && value.chars().all(|c| c.is_ascii_hexdigit()) {
            return Some(value.to_owned());
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn finds_the_queries_the_code_names() {
        let code = r#"x=new a.l("home","query","b15801631eddd11480e2ffff75f2e7e68678c3f2fa4e9893829ee6b7dff1ff0b",null),y=new a.l("addToLibrary","mutation","0000000000000000000000000000000000000000000000000000000000000001",null)"#;
        let found = operation_hashes(code);
        assert_eq!(
            found.get("home").map(String::as_str),
            Some("b15801631eddd11480e2ffff75f2e7e68678c3f2fa4e9893829ee6b7dff1ff0b")
        );
        assert!(found.contains_key("addToLibrary"));
    }

    #[test]
    fn finds_a_lazily_loaded_file() {
        let main = r#"u.u=e=>""+(({1328:"xpui-pip-mini-player",2040:"browse-v2"})[e]||e)+"."+({1328:"9e39c6b6",2040:"0badf00d"})[e]+".js""#;
        assert_eq!(
            chunk_url(
                main,
                "https://cdn.example/build/web-player/web-player.8a165f80.js",
                "browse-v2"
            )
            .as_deref(),
            Some("https://cdn.example/build/web-player/browse-v2.0badf00d.js")
        );
    }

    #[test]
    fn finds_the_web_players_script() {
        let page = r#"<link href="https://open.spotifycdn.com/cdn/build/web-player/web-player.7b0a7f39.css"/><script src="https://open.spotifycdn.com/cdn/build/web-player/web-player.8a165f80.js"></script>"#;
        assert_eq!(
            web_player_script(page).as_deref(),
            Some("https://open.spotifycdn.com/cdn/build/web-player/web-player.8a165f80.js")
        );
    }
}
