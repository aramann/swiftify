//! the login a spotify app hands soloist over zeroconf (`addUser`), made from
//! the session's own, so soloist on this computer is logged in without
//! being picked in another app.
//!
//! soloist's `getInfo` says how it wants it (`authInfo`): an authorization
//! code for its own client, bound to its key (dpop) and to a pkce challenge
//! only it can answer. the session's login5 token is traded for one at
//! spotify's token endpoint (an oauth token exchange, as spotify's apps do),
//! and handed over as an `AuthToken` with `tokenType=auth_token`. soloist
//! then logs in with it itself; nothing it could log in with leaves this
//! computer but to spotify.

use base64::{
    Engine,
    engine::general_purpose::{STANDARD as BASE64, STANDARD_NO_PAD, URL_SAFE_NO_PAD},
};
use librespot::core::Session;
use p256::ecdsa::{Signature, SigningKey, signature::Signer};
use serde::Serialize;
use serde_json::{Value, json};
use std::time::{SystemTime, UNIX_EPOCH};

const TOKEN_URL: &str = "https://accounts.spotify.com/api/token";

/// what soloist's `authInfo` asks a login to be made for
#[derive(Debug, PartialEq)]
pub struct AuthInfo {
    /// the login attempt it belongs to, given back with the code
    pub id: String,
    /// soloist's own client, the code's audience
    pub client_id: String,
    /// the thumbprint of the key the code is bound to
    pub jkt: String,
    pub code_challenge: String,
}

/// the form fields of an `addUser` request, besides `action`
#[derive(Debug, Serialize)]
pub struct AddUser {
    #[serde(rename = "userName")]
    pub user_name: String,
    pub blob: String,
    #[serde(rename = "tokenType")]
    pub token_type: &'static str,
}

/// the `addUser` that logs soloist, whose `getInfo` gave `auth_info`, in as
/// the session's user
pub async fn add_user(session: &Session, auth_info: &str) -> Result<AddUser, String> {
    let info = parse_auth_info(auth_info)?;
    let subject = session
        .login5()
        .auth_token()
        .await
        .map_err(|error| format!("no token to log Soloist in with: {error}"))?
        .access_token;
    let code = exchange(&subject, &session.client_id(), &info).await?;
    Ok(AddUser {
        user_name: session.username(),
        blob: BASE64.encode(auth_token(&info.id, &code)),
        token_type: "auth_token",
    })
}

/// `AuthInfo { 1 id, 2 client_id, 3 { 1 DpopBoundAuthCodeInfo { 1 jkt, 2 code_challenge } } }`
pub fn parse_auth_info(encoded: &str) -> Result<AuthInfo, String> {
    let bytes = STANDARD_NO_PAD
        .decode(encoded.trim().trim_end_matches('='))
        .map_err(|error| format!("Soloist's login request is damaged: {error}"))?;
    let missing = |what: &str| format!("Soloist's login request has no {what}");
    let text = |bytes: &[u8]| String::from_utf8_lossy(bytes).into_owned();
    let dpop = field(&bytes, 3)
        .and_then(|info| field(info, 1))
        .ok_or_else(|| missing("dpop-bound code request"))?;
    Ok(AuthInfo {
        id: field(&bytes, 1).map(text).ok_or_else(|| missing("id"))?,
        client_id: field(&bytes, 2).map(text).ok_or_else(|| missing("client"))?,
        jkt: field(dpop, 1).map(text).ok_or_else(|| missing("key"))?,
        code_challenge: field(dpop, 2).map(text).ok_or_else(|| missing("challenge"))?,
    })
}

/// `AuthToken { 1 auth_info_id, 10 DpopBoundAuthCode { 1 value } }`
fn auth_token(auth_info_id: &str, code: &str) -> Vec<u8> {
    let mut inner = Vec::new();
    put_field(&mut inner, 1, code.as_bytes());
    let mut token = Vec::new();
    put_field(&mut token, 1, auth_info_id.as_bytes());
    put_field(&mut token, 10, &inner);
    token
}

/// the session's token traded for an authorization code for soloist's
/// client, bound to its key and challenge
async fn exchange(subject: &str, client_id: &str, info: &AuthInfo) -> Result<String, String> {
    let form = [
        ("grant_type", "urn:ietf:params:oauth:grant-type:token-exchange"),
        ("client_id", client_id),
        ("subject_token", subject),
        ("subject_token_type", "urn:ietf:params:oauth:token-type:access_token"),
        ("requested_token_type", "urn:spotify:params:oauth:authorization_code"),
        ("audience", &info.client_id),
        ("resource", "urn:spotify:resources:connect"),
        ("scope", "streaming"),
        ("code_challenge", &info.code_challenge),
        ("code_challenge_method", "S256"),
        ("dpop_jkt", &info.jkt),
    ];
    let proof = Dpop::new();
    let client = reqwest::Client::new();
    let mut nonce: Option<String> = None;
    // the endpoint may ask for a nonce of its own in the proof, once
    for _ in 0..2 {
        let response = client
            .post(TOKEN_URL)
            .header("DPoP", proof.proof("POST", TOKEN_URL, nonce.as_deref()))
            .form(&form)
            .send()
            .await
            .map_err(|error| format!("couldn't reach Spotify to log Soloist in: {error}"))?;
        let status = response.status();
        let asked_nonce = response
            .headers()
            .get("DPoP-Nonce")
            .and_then(|value| value.to_str().ok())
            .map(str::to_owned);
        let body: Value = response.json().await.unwrap_or(Value::Null);
        if body["error"] == "use_dpop_nonce" && asked_nonce.is_some() && nonce.is_none() {
            nonce = asked_nonce;
            continue;
        }
        if let (true, Some(code)) = (status.is_success(), body["access_token"].as_str()) {
            return Ok(code.to_owned());
        }
        let reason = body["error_description"].as_str().or(body["error"].as_str()).unwrap_or("");
        return Err(format!("Spotify wouldn't log Soloist in ({status} {reason})").trim().to_owned());
    }
    Err("Spotify kept asking for another proof".to_owned())
}

/// a proof of holding a key (rfc 9449), made with a key of its own for one
/// exchange; spotify binds the code to whatever key soloist named instead
struct Dpop {
    key: SigningKey,
    jwk: Value,
}

impl Dpop {
    fn new() -> Self {
        let key = loop {
            if let Ok(key) = SigningKey::from_bytes(&rand::random::<[u8; 32]>().into()) {
                break key;
            }
        };
        let point = key.verifying_key().to_encoded_point(false);
        let coordinate = |value: Option<&p256::FieldBytes>| URL_SAFE_NO_PAD.encode(value.map(|v| v.as_slice()).unwrap_or(&[]));
        let jwk = json!({"kty": "EC", "crv": "P-256", "x": coordinate(point.x()), "y": coordinate(point.y())});
        Self { key, jwk }
    }

    fn proof(&self, method: &str, url: &str, nonce: Option<&str>) -> String {
        let header = json!({"typ": "dpop+jwt", "alg": "ES256", "jwk": self.jwk});
        let issued = SystemTime::now().duration_since(UNIX_EPOCH).map(|time| time.as_secs()).unwrap_or(0);
        let mut claims = json!({
            "jti": URL_SAFE_NO_PAD.encode(rand::random::<[u8; 16]>()),
            "htm": method,
            "htu": url,
            "iat": issued,
        });
        if let Some(nonce) = nonce {
            claims["nonce"] = json!(nonce);
        }
        let signed = format!(
            "{}.{}",
            URL_SAFE_NO_PAD.encode(header.to_string()),
            URL_SAFE_NO_PAD.encode(claims.to_string())
        );
        let signature: Signature = self.key.sign(signed.as_bytes());
        format!("{signed}.{}", URL_SAFE_NO_PAD.encode(signature.to_bytes()))
    }
}

// --- the little of protobuf's wire format this needs ----------------------------------

fn read_varint(bytes: &[u8], at: &mut usize) -> Option<u64> {
    let mut value = 0u64;
    for shift in (0..64).step_by(7) {
        let byte = *bytes.get(*at)?;
        *at += 1;
        value |= u64::from(byte & 0x7f) << shift;
        if byte & 0x80 == 0 {
            return Some(value);
        }
    }
    None
}

/// the first length-delimited field `number` of a message
fn field(message: &[u8], number: u64) -> Option<&[u8]> {
    let mut at = 0;
    while at < message.len() {
        let key = read_varint(message, &mut at)?;
        match key & 7 {
            0 => {
                read_varint(message, &mut at)?;
            }
            1 => at += 8,
            5 => at += 4,
            2 => {
                let length = usize::try_from(read_varint(message, &mut at)?).ok()?;
                let value = message.get(at..at.checked_add(length)?)?;
                at += length;
                if key >> 3 == number {
                    return Some(value);
                }
            }
            _ => return None,
        }
    }
    None
}

fn put_varint(out: &mut Vec<u8>, mut value: u64) {
    while value >= 0x80 {
        out.push((value as u8 & 0x7f) | 0x80);
        value >>= 7;
    }
    out.push(value as u8);
}

fn put_field(out: &mut Vec<u8>, number: u64, value: &[u8]) {
    put_varint(out, number << 3 | 2);
    put_varint(out, value.len() as u64);
    out.extend_from_slice(value);
}

#[cfg(test)]
mod tests {
    use super::*;
    use p256::ecdsa::{VerifyingKey, signature::Verifier};

    #[test]
    fn reads_what_soloist_asks_for() {
        // soloist 2.0's getInfo authInfo, its codes replaced
        let mut dpop = Vec::new();
        put_field(&mut dpop, 1, b"thumbprint");
        put_field(&mut dpop, 2, b"challenge");
        let mut info = Vec::new();
        put_field(&mut info, 1, &dpop);
        let mut message = Vec::new();
        put_field(&mut message, 1, b"attempt");
        put_field(&mut message, 2, b"334d00fed24f4e7b9abbe02ee28e0b5f");
        put_field(&mut message, 3, &info);
        assert_eq!(
            parse_auth_info(&BASE64.encode(&message)).unwrap(),
            AuthInfo {
                id: "attempt".to_owned(),
                client_id: "334d00fed24f4e7b9abbe02ee28e0b5f".to_owned(),
                jkt: "thumbprint".to_owned(),
                code_challenge: "challenge".to_owned(),
            }
        );
        assert!(parse_auth_info("").is_err());
    }

    #[test]
    fn reads_the_auth_info_soloist_gave() {
        // as a soloist 2.0.0.24 answered getInfo
        let info = parse_auth_info(
            "CiRlMGVhMTM5Zi1jNzFiLTQzZjQtYTgxYi05YTk4NTY2YzRiNjQSIDMzNGQwMGZlZDI0ZjRlN2I5YWJiZTAyZWUyOGUwYjVmGlwKWgorVEFTNTNFMExteVg2Y005SzhvMDFXbzkyNzdaNURiQXlkeWpxZXJZSHpQTRIrVG1kZUJkMmVRUUI1M3Aya3pLaXRKRmx4ZjJSQUkzS3o5ZzBFcUZqbjZnWQ==",
        )
        .unwrap();
        assert_eq!(info.id, "e0ea139f-c71b-43f4-a81b-9a98566c4b64");
        assert_eq!(info.client_id, "334d00fed24f4e7b9abbe02ee28e0b5f");
        assert_eq!(info.jkt.len(), 43);
        assert_eq!(info.code_challenge.len(), 43);
    }

    #[test]
    fn hands_the_code_back_with_its_attempt() {
        let token = auth_token("attempt", "code");
        assert_eq!(field(&token, 1), Some(&b"attempt"[..]));
        assert_eq!(field(field(&token, 10).unwrap(), 1), Some(&b"code"[..]));
    }

    #[test]
    fn a_proof_is_signed_by_the_key_it_names() {
        let dpop = Dpop::new();
        let proof = dpop.proof("POST", TOKEN_URL, Some("nonce"));
        let parts: Vec<&str> = proof.split('.').collect();
        assert_eq!(parts.len(), 3);
        let header: Value = serde_json::from_slice(&URL_SAFE_NO_PAD.decode(parts[0]).unwrap()).unwrap();
        let claims: Value = serde_json::from_slice(&URL_SAFE_NO_PAD.decode(parts[1]).unwrap()).unwrap();
        assert_eq!(header["alg"], "ES256");
        assert_eq!(header["typ"], "dpop+jwt");
        assert_eq!(claims["htm"], "POST");
        assert_eq!(claims["htu"], TOKEN_URL);
        assert_eq!(claims["nonce"], "nonce");

        let x = URL_SAFE_NO_PAD.decode(header["jwk"]["x"].as_str().unwrap()).unwrap();
        let y = URL_SAFE_NO_PAD.decode(header["jwk"]["y"].as_str().unwrap()).unwrap();
        let point = p256::EncodedPoint::from_affine_coordinates(x.as_slice().into(), y.as_slice().into(), false);
        let key = VerifyingKey::from_encoded_point(&point).unwrap();
        let signature = Signature::from_slice(&URL_SAFE_NO_PAD.decode(parts[2]).unwrap()).unwrap();
        key.verify(format!("{}.{}", parts[0], parts[1]).as_bytes(), &signature).unwrap();
    }
}
