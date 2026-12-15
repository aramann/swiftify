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

//! spotify's home, its categories and their pages, as its own apps show
//! them (read from pathfinder), and a song's radio. the web api lost all of
//! these for apps made since november 2024.
//!
//! pathfinder's answers are deep and change shape now and then, so they are
//! read here into a few flat shapes, and whatever isn't understood is left
//! out rather than failing the page.

use librespot::{
    core::{Session, SpotifyUri},
    protocol::playlist4_external::SelectedListContent,
};
use protobuf::Message;
use reqwest::Method;
use serde::Serialize;
use serde_json::{Value, json};

use crate::pathfinder::{self, BROWSE_ALL, BROWSE_PAGE, HOME};

/// items asked for per shelf
const SHELF_LENGTH: u32 = 20;

#[derive(Serialize, Debug, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct Category {
    pub uri: String,
    pub title: String,
    /// `#rrggbb`
    pub color: String,
    pub artwork_url: String,
}

#[derive(Serialize, Debug, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct Item {
    /// playlist, album, artist or category
    pub kind: &'static str,
    pub uri: String,
    pub name: String,
    pub subtitle: String,
    pub artwork_url: String,
    /// a category's colour, `#rrggbb`
    #[serde(skip_serializing_if = "String::is_empty")]
    pub color: String,
}

#[derive(Serialize, Debug, PartialEq)]
pub struct Section {
    pub uri: String,
    pub title: String,
    pub items: Vec<Item>,
}

#[derive(Serialize, Debug, PartialEq)]
pub struct Page {
    pub title: String,
    pub color: String,
    pub greeting: String,
    pub sections: Vec<Section>,
}

#[derive(Serialize)]
struct Categories {
    categories: Vec<Category>,
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct Radio {
    uri: String,
    name: String,
    description: String,
    artwork_url: String,
}

pub async fn categories_json(session: &Session, locale: &str) -> Result<String, String> {
    let variables = json!({
        "pagePagination": {"offset": 0, "limit": 10},
        "sectionPagination": {"offset": 0, "limit": 99},
        "browseEndUserIntegration": "INTEGRATION_WEB_PLAYER",
    });
    let answer = pathfinder::query(session, &BROWSE_ALL, variables, locale).await?;
    encode(&Categories {
        categories: read_categories(&answer),
    })
}

pub async fn page_json(session: &Session, uri: &str, locale: &str) -> Result<String, String> {
    if !uri.starts_with("spotify:page:") {
        return Err(format!("not a spotify page: {uri}"));
    }
    let variables = json!({
        "uri": uri,
        "pagePagination": {"offset": 0, "limit": 20},
        "sectionPagination": {"offset": 0, "limit": SHELF_LENGTH},
        "browseEndUserIntegration": "INTEGRATION_WEB_PLAYER",
        "includeEpisodeContentRatingsV2": false,
    });
    let answer = pathfinder::query(session, &BROWSE_PAGE, variables, locale).await?;
    encode(&read_page(&answer))
}

pub async fn home_json(session: &Session, locale: &str, time_zone: &str) -> Result<String, String> {
    let variables = json!({
        "timeZone": time_zone,
        "sp_t": "",
        "facet": "",
        "sectionItemsLimit": SHELF_LENGTH,
        "includeHomeChapterVideoCards": false,
        "homeEndUserIntegration": "INTEGRATION_WEB_PLAYER",
        "includeEpisodeContentRatingsV2": false,
    });
    let answer = pathfinder::query(session, &HOME, variables, locale).await?;
    encode(&read_home(&answer))
}

/// the radio spotify makes from a song: a playlist of its own, named and
/// with a cover
pub async fn track_radio_json(session: &Session, track_uri: &str) -> Result<String, String> {
    let track = match SpotifyUri::from_uri(track_uri) {
        Ok(uri @ SpotifyUri::Track { .. }) => uri,
        _ => return Err(format!("not a spotify song: {track_uri}")),
    };
    let bytes = session
        .spclient()
        .get_radio_for_track(&track)
        .await
        .map_err(|error| format!("Spotify would not make a radio: {error}"))?;
    let answer: Value = serde_json::from_slice(&bytes)
        .map_err(|error| format!("Spotify's radio couldn't be read: {error}"))?;
    let uri = answer
        .pointer("/mediaItems/0/uri")
        .and_then(Value::as_str)
        .filter(|uri| uri.starts_with("spotify:playlist:"))
        .ok_or_else(|| "Spotify has no radio for this song".to_owned())?
        .to_owned();
    let id = uri.trim_start_matches("spotify:playlist:");
    // the list's own name and cover, from the first of its pages
    let bytes = session
        .spclient()
        .request(
            &Method::GET,
            &format!("/playlist/v2/playlist/{id}?from=0&length=0"),
            None,
            None,
        )
        .await
        .map_err(|error| format!("Spotify would not send the radio: {error}"))?;
    let list = SelectedListContent::parse_from_bytes(&bytes)
        .map_err(|error| format!("the radio could not be read: {error}"))?;
    let attributes = list.attributes.get_or_default();
    let artwork_url = attributes
        .picture_size
        .iter()
        .find(|size| size.target_name() == "default")
        .or_else(|| attributes.picture_size.first())
        .map(|size| size.url().to_owned())
        .unwrap_or_default();
    encode(&Radio {
        uri,
        name: attributes.name().to_owned(),
        description: plain_text(attributes.description()),
        artwork_url,
    })
}

fn encode(value: &impl Serialize) -> Result<String, String> {
    serde_json::to_string(value).map_err(|error| format!("failed to encode the page: {error}"))
}

// --- reading pathfinder's answers ---------------------------------------------------

fn text<'a>(value: &'a Value, pointer: &str) -> &'a str {
    value
        .pointer(pointer)
        .and_then(Value::as_str)
        .unwrap_or_default()
}

/// a title, in the shape pathfinder gives most of them
fn label(title: &Value) -> String {
    let label = text(title, "/transformedLabel");
    if label.is_empty() {
        text(title, "/text")
    } else {
        label
    }
    .trim()
    .to_owned()
}

fn items<'a>(value: &'a Value, pointer: &str) -> impl Iterator<Item = &'a Value> {
    value
        .pointer(pointer)
        .and_then(Value::as_array)
        .into_iter()
        .flatten()
}

/// the picture to show from a list of sizes: the first at least 300 wide,
/// else the largest, else whichever there is
fn picture(sources: Option<&Value>) -> String {
    let sources: Vec<&Value> = sources
        .and_then(Value::as_array)
        .into_iter()
        .flatten()
        .collect();
    let width = |source: &&Value| source.get("width").and_then(Value::as_u64);
    let url = |source: &Value| text(source, "/url").to_owned();
    let mut sized: Vec<&&Value> = sources
        .iter()
        .filter(|source| width(source).is_some())
        .collect();
    sized.sort_by_key(|source| width(source));
    sized
        .iter()
        .find(|source| width(source).unwrap_or(0) >= 300)
        .or_else(|| sized.last())
        .map(|source| url(source))
        .or_else(|| sources.first().map(|source| url(source)))
        .unwrap_or_default()
}

/// a category card, wherever pathfinder puts one
fn category(item: &Value) -> Option<Category> {
    let uri = text(item, "/uri");
    let card = item.pointer("/content/data/data/cardRepresentation")?;
    if !uri.starts_with("spotify:page:") {
        return None;
    }
    let title = label(card.get("title")?);
    if title.is_empty() {
        return None;
    }
    Some(Category {
        uri: uri.to_owned(),
        title,
        color: text(card, "/backgroundColor/hex").to_owned(),
        artwork_url: picture(card.pointer("/artwork/sources")),
    })
}

fn read_categories(answer: &Value) -> Vec<Category> {
    items(answer, "/data/browseStart/sections/items")
        .flat_map(|section| items(section, "/sectionItems/items"))
        .filter_map(category)
        .collect()
}

/// a playlist, album or artist, or a category within a page; anything else
/// (podcasts, episodes, what spotify hides) is left out
fn item(entry: &Value) -> Option<Item> {
    if let Some(category) = category(entry) {
        return Some(Item {
            kind: "category",
            uri: category.uri,
            name: category.title,
            subtitle: String::new(),
            artwork_url: category.artwork_url,
            color: category.color,
        });
    }
    let data = entry.pointer("/content/data")?;
    let uri = data
        .get("uri")
        .and_then(Value::as_str)
        .unwrap_or_else(|| text(entry, "/uri"))
        .to_owned();
    let (kind, name, subtitle, artwork_url) = match text(data, "/__typename") {
        "Playlist" => {
            let description = plain_text(text(data, "/description"));
            let owner = text(data, "/ownerV2/data/name").to_owned();
            let subtitle = if description.is_empty() {
                owner
            } else {
                description
            };
            (
                "playlist",
                text(data, "/name"),
                subtitle,
                picture(data.pointer("/images/items/0/sources")),
            )
        }
        "Album" => {
            let artists: Vec<&str> = items(data, "/artists/items")
                .map(|artist| text(artist, "/profile/name"))
                .filter(|name| !name.is_empty())
                .collect();
            (
                "album",
                text(data, "/name"),
                artists.join(", "),
                picture(data.pointer("/coverArt/sources")),
            )
        }
        "Artist" => (
            "artist",
            text(data, "/profile/name"),
            String::new(),
            picture(data.pointer("/visuals/avatarImage/sources")),
        ),
        _ => return None,
    };
    let prefix = format!("spotify:{kind}:");
    if name.is_empty() || !uri.starts_with(&prefix) {
        return None;
    }
    Some(Item {
        kind,
        uri,
        name: name.trim().to_owned(),
        subtitle,
        artwork_url,
        color: String::new(),
    })
}

fn section(entry: &Value, title: String) -> Option<Section> {
    let items: Vec<Item> = items(entry, "/sectionItems/items")
        .filter_map(item)
        .collect();
    (!items.is_empty()).then(|| Section {
        uri: text(entry, "/uri").to_owned(),
        title,
        items,
    })
}

fn read_page(answer: &Value) -> Page {
    let browse = answer.pointer("/data/browse").unwrap_or(&Value::Null);
    Page {
        title: browse
            .pointer("/header/title")
            .map(label)
            .unwrap_or_default(),
        color: text(browse, "/header/color/hex").to_owned(),
        greeting: String::new(),
        sections: items(browse, "/sections/items")
            .filter_map(|entry| {
                section(
                    entry,
                    entry.pointer("/data/title").map(label).unwrap_or_default(),
                )
            })
            .collect(),
    }
}

/// the home page's shelves. the shortcuts at the top come untitled, and the
/// feed below the shelves (one card under each title) is left out
fn read_home(answer: &Value) -> Page {
    let home = answer.pointer("/data/home").unwrap_or(&Value::Null);
    let sections = items(home, "/sectionContainer/sections/items")
        .filter_map(|entry| {
            let title = entry.pointer("/data/title").map(label).unwrap_or_default();
            match text(entry, "/data/__typename") {
                "HomeGenericSectionData" if !title.is_empty() => section(entry, title),
                "HomeShortsSectionData" => section(entry, String::new()),
                _ => None,
            }
        })
        .collect();
    Page {
        title: String::new(),
        color: String::new(),
        greeting: home.pointer("/greeting").map(label).unwrap_or_default(),
        sections,
    }
}

/// a description as spotify writes them, with links and entities, as text
fn plain_text(html: &str) -> String {
    let mut text = String::with_capacity(html.len());
    let mut in_tag = false;
    for character in html.chars() {
        match character {
            '<' => in_tag = true,
            '>' if in_tag => in_tag = false,
            _ if !in_tag => text.push(character),
            _ => {}
        }
    }
    text.replace("&amp;", "&")
        .replace("&quot;", "\"")
        .replace("&#x27;", "'")
        .replace("&#39;", "'")
        .replace("&lt;", "<")
        .replace("&gt;", ">")
        .trim()
        .to_owned()
}

/// ids asked for in one go: what spotify's own clients send
const FEATURES_PER_ASK: usize = 100;

/// how a song sounds, as spotify measured it: what the old web api's audio
/// features gave, now only to its own apps
#[derive(Serialize)]
struct Features {
    id: String,
    energy: f64,
    valence: f64,
    tempo: f64,
    danceability: f64,
    acousticness: f64,
    loudness: f64,
}

/// how each of `ids` (bare base62 track ids) sounds, as json `{features:
/// [{id, energy, valence, tempo, danceability, acousticness, loudness}]}`:
/// the songs spotify has no measure of are left out
pub async fn audio_features_json(session: &Session, ids: &[String]) -> Result<String, String> {
    let mut features = Vec::new();
    for chunk in ids.chunks(FEATURES_PER_ASK) {
        let wanted: Vec<&str> = chunk
            .iter()
            .map(String::as_str)
            .filter(|id| id.len() == 22 && id.bytes().all(|byte| byte.is_ascii_alphanumeric()))
            .collect();
        if wanted.is_empty() {
            continue;
        }
        let bytes = session
            .spclient()
            .request(
                &Method::GET,
                &format!("/audio-attributes/v1/audio-features?ids={}&format=json", wanted.join(",")),
                None,
                None,
            )
            .await
            .map_err(|error| format!("Spotify would not say how the songs sound: {error}"))?;
        let answer: Value = serde_json::from_slice(&bytes)
            .map_err(|error| format!("How the songs sound couldn't be read: {error}"))?;
        features.extend(read_features(&answer));
    }
    Ok(json!({ "features": features }).to_string())
}

fn read_features(answer: &Value) -> Vec<Features> {
    let number = |item: &Value, key: &str| item.get(key).and_then(Value::as_f64);
    answer
        .get("audio_features")
        .and_then(Value::as_array)
        .into_iter()
        .flatten()
        .filter_map(|item| {
            Some(Features {
                id: item.get("id")?.as_str()?.to_owned(),
                energy: number(item, "energy")?,
                valence: number(item, "valence")?,
                tempo: number(item, "tempo").unwrap_or(0.0),
                danceability: number(item, "danceability").unwrap_or(0.0),
                acousticness: number(item, "acousticness").unwrap_or(0.0),
                loudness: number(item, "loudness").unwrap_or(0.0),
            })
        })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn playlist(uri: &str, name: &str) -> Value {
        json!({"uri": uri, "content": {"__typename": "PlaylistResponseWrapper", "data": {
            "__typename": "Playlist", "uri": uri, "name": name,
            "description": "ЛСП, <a href=\"spotify:artist:1\">MORGENSHTERN</a> &amp; more",
            "ownerV2": {"data": {"name": "Spotify"}},
            "images": {"items": [{"sources": [{"url": "https://pickasso/1", "width": null, "height": null}]}]}}}})
    }

    #[test]
    fn reads_the_categories() {
        let answer = json!({"data": {"browseStart": {"sections": {"items": [{"sectionItems": {"items": [
            {"uri": "spotify:page:0JQ5DAqbMKFEC4WFtoNRpw", "content": {"data": {"data": {"cardRepresentation": {
                "title": {"transformedLabel": "Поп"}, "backgroundColor": {"hex": "#477d95"},
                "artwork": {"sources": [{"url": "https://i.scdn.co/image/pop", "width": 300, "height": 300}]}}}}}},
            {"uri": "spotify:page:empty", "content": {"data": {"data": {"cardRepresentation": {"title": {}}}}}}
        ]}}]}}}});
        assert_eq!(
            read_categories(&answer),
            vec![Category {
                uri: "spotify:page:0JQ5DAqbMKFEC4WFtoNRpw".into(),
                title: "Поп".into(),
                color: "#477d95".into(),
                artwork_url: "https://i.scdn.co/image/pop".into(),
            }]
        );
    }

    #[test]
    fn keeps_the_shelves_it_can_show() {
        let answer = json!({"data": {"home": {"greeting": {"transformedLabel": "Добрый вечер"},
        "sectionContainer": {"sections": {"items": [
            {"uri": "spotify:section:made", "data": {"__typename": "HomeGenericSectionData",
                "title": {"transformedLabel": "Только для тебя"}},
             "sectionItems": {"items": [playlist("spotify:playlist:37i9dQZF1E39Fd6vWqbtbe", "Микс дня #1"),
                {"uri": "spotify:playlist:gone", "content": {"data": {"__typename": "NotFound"}}}]}},
            {"uri": "spotify:section:shows", "data": {"__typename": "HomeGenericSectionData",
                "title": {"transformedLabel": "Шоу"}},
             "sectionItems": {"items": [{"content": {"data": {"__typename": "Podcast", "uri": "spotify:show:1"}}}]}},
            {"uri": "spotify:section:feed", "data": {"__typename": "HomeFeedBaselineSectionData",
                "title": {"transformedLabel": "Для тебя"}},
             "sectionItems": {"items": [playlist("spotify:playlist:feed", "Feed")]}}
        ]}}}}});
        let page = read_home(&answer);
        assert_eq!(page.greeting, "Добрый вечер");
        assert_eq!(page.sections.len(), 1);
        assert_eq!(page.sections[0].title, "Только для тебя");
        assert_eq!(
            page.sections[0].items,
            vec![Item {
                kind: "playlist",
                uri: "spotify:playlist:37i9dQZF1E39Fd6vWqbtbe".into(),
                name: "Микс дня #1".into(),
                subtitle: "ЛСП, MORGENSHTERN & more".into(),
                artwork_url: "https://pickasso/1".into(),
                color: String::new(),
            }]
        );
    }

    #[test]
    fn picks_a_picture_big_enough() {
        let sources = json!([{"url": "a", "width": 64}, {"url": "b", "width": 640}, {"url": "c", "width": 300}]);
        assert_eq!(picture(Some(&sources)), "c");
        let small = json!([{"url": "a", "width": 64}, {"url": "b", "width": 160}]);
        assert_eq!(picture(Some(&small)), "b");
    }

    #[test]
    fn reads_how_songs_sound() {
        let answer = json!({"audio_features": [
            {"id": "4uLU6hMCjMI75M1A2tKUQC", "energy": 0.9, "valence": 0.4, "tempo": 128.0,
             "danceability": 0.7, "acousticness": 0.01, "loudness": -5.2},
            null,
            {"id": "0VjIjW4GlUZAMYd2vXMi3b"}
        ]});
        let features = read_features(&answer);
        assert_eq!(features.len(), 1);
        assert_eq!(features[0].id, "4uLU6hMCjMI75M1A2tKUQC");
        assert_eq!(features[0].energy, 0.9);
        assert_eq!(features[0].tempo, 128.0);
    }
}
