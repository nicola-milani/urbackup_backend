/*************************************************************************
*    UrBackup - Client/Server backup system
*    Copyright (C) 2011-2016 Martin Raiber
*
*    This program is free software: you can redistribute it and/or modify
*    it under the terms of the GNU Affero General Public License as published by
*    the Free Software Foundation, either version 3 of the License, or
*    (at your option) any later version.
*
*    This program is distributed in the hope that it will be useful,
*    but WITHOUT ANY WARRANTY; without even the implied warranty of
*    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*    GNU Affero General Public License for more details.
*
*    You should have received a copy of the GNU Affero General Public License
*    along with this program.  If not, see <http://www.gnu.org/licenses/>.
**************************************************************************/

#ifndef CLIENT_ONLY

/*
* OpenID Connect login (authorization code flow with PKCE, confidential client)
*
* oidc_start creates an anonymous transit session holding state, nonce and PKCE
* verifier and answers the authorization URL. The state sent to the provider is
* <transit session id>.<random state>. oidc_callback removes the transit session
* (single use), exchanges the code at the token endpoint, checks the ID token
* claims and creates a new session with the rights of the first group of the
* user that matches the group to rights mapping (groups from the ID token, or
* from the userinfo endpoint if the ID token has none). The answer page stores the
* new session only if the browser has the state of oidc_start in its
* sessionStorage (login CSRF).
*
* The issuer and the endpoints have to be https:// URLs (http:// only with the
* setting oidc_allow_insecure_http, for tests). Requests to the provider do
* not follow redirects.
*
* The signature of the ID token is not checked: the ID token is only taken from
* the direct (TLS) response of the token endpoint, never from the browser
* (OpenID Connect Core 1.0, 3.1.3.7).
*/

#include "action_header.h"
#include "login.h"
#include "oidc.h"
#include "../server_settings.h"
#include "../../urlplugin/IUrlFactory.h"
#include "../../cryptoplugin/ICryptoFactory.h"
#include "../../urbackupcommon/glob.h"
#include "../../Interface/Mutex.h"
#include <json/json.h>
#include <ctime>

extern IUrlFactory *url_fak;
extern ICryptoFactory *crypto_fak;

namespace
{
	const size_t oidc_random_bytes = 32;
	const char* oidc_http_timeout_s = "30";
	//Provider configurations are cached for this long (oidc_start is unauthenticated)
	const int64 oidc_discovery_cache_ms = 10 * 60 * 1000;
	//A login has to be finished at the provider within this time
	const int64 oidc_transit_max_age_s = 10 * 60;

	struct SOIDCCachedProvider
	{
		SOIDCProvider provider;
		int64 time_ms;
	};

	IMutex* discovery_cache_mutex = NULL;
	std::map<std::string, SOIDCCachedProvider> discovery_cache;

	std::string base64url(const std::string& data)
	{
		std::string ret = base64_encode(reinterpret_cast<const unsigned char*>(data.c_str()),
			static_cast<unsigned int>(data.size()));

		std::string out;
		out.reserve(ret.size());
		for (size_t i = 0; i < ret.size(); ++i)
		{
			if (ret[i] == '+') out += '-';
			else if (ret[i] == '/') out += '_';
			else if (ret[i] != '=') out += ret[i];
		}
		return out;
	}

	bool base64urlDecode(const std::string& data, std::string& ret)
	{
		std::string b64;
		b64.reserve(data.size() + 3);
		for (size_t i = 0; i < data.size(); ++i)
		{
			char ch = data[i];
			if (ch == '-') b64 += '+';
			else if (ch == '_') b64 += '/';
			else if ((ch >= 'A' && ch <= 'Z')
				|| (ch >= 'a' && ch <= 'z')
				|| (ch >= '0' && ch <= '9'))
				b64 += ch;
			else
				return false;
		}
		if (b64.size() % 4 == 1)
		{
			return false;
		}
		while (b64.size() % 4 != 0)
		{
			b64 += '=';
		}
		ret = base64_decode(b64);
		return true;
	}

	std::string randomBase64url()
	{
		std::string rnd;
		rnd.resize(oidc_random_bytes);
		Server->secureRandomFill(&rnd[0], rnd.size());
		return base64url(rnd);
	}

	std::string urlEncode(const std::string& str)
	{
		static const char hex[] = "0123456789ABCDEF";
		std::string ret;
		ret.reserve(str.size() * 3);
		for (size_t i = 0; i < str.size(); ++i)
		{
			unsigned char ch = static_cast<unsigned char>(str[i]);
			if ((ch >= 'A' && ch <= 'Z')
				|| (ch >= 'a' && ch <= 'z')
				|| (ch >= '0' && ch <= '9')
				|| ch == '-' || ch == '_' || ch == '.' || ch == '~')
			{
				ret += static_cast<char>(ch);
			}
			else
			{
				ret += '%';
				ret += hex[ch >> 4];
				ret += hex[ch & 0x0F];
			}
		}
		return ret;
	}

	std::string normalizeIssuer(std::string issuer)
	{
		issuer = trim(issuer);
		while (!issuer.empty() && issuer[issuer.size() - 1] == '/')
		{
			issuer.erase(issuer.size() - 1);
		}
		return issuer;
	}

	bool isAllowedUrl(const std::string& url, const SOIDCSettings& settings)
	{
		//Without a signature check, TLS is the only protection of the ID token
		return next(url, 0, "https://")
			|| (settings.allow_insecure_http && next(url, 0, "http://"));
	}

	std::string logSafe(const std::string& str)
	{
		std::string ret;
		for (size_t i = 0; i < str.size() && i < 256; ++i)
		{
			unsigned char ch = static_cast<unsigned char>(str[i]);
			ret += (ch < 0x20 || ch == 0x7F) ? '?' : static_cast<char>(ch);
		}
		return ret;
	}

	bool constantTimeEquals(const std::string& a, const std::string& b)
	{
		if (a.size() != b.size())
		{
			return false;
		}
		unsigned char diff = 0;
		for (size_t i = 0; i < a.size(); ++i)
		{
			diff |= static_cast<unsigned char>(a[i] ^ b[i]);
		}
		return diff == 0;
	}

	bool parseJsonObject(const std::string& data, Json::Value& root)
	{
		Json::CharReaderBuilder builder;
		Json::CharReader* reader = builder.newCharReader();
		std::string errs;
		bool ok = reader->parse(data.c_str(), data.c_str() + data.size(), &root, &errs);
		delete reader;
		return ok && root.isObject();
	}

	bool requestJson(const std::string& url, str_map& params, Json::Value& root, const std::string& what, std::string* err = NULL)
	{
		params["timeout"] = oidc_http_timeout_s;
		params["connecttimeout"] = oidc_http_timeout_s;
		params["addheader0"] = "Accept: application/json";
		params["follow_location"] = "0";

		std::string body;
		long http_code = 0;
		std::string errmsg;
		if (!url_fak->requestUrl(url, params, body, http_code, &errmsg))
		{
			Server->Log("OpenID Connect: " + what + " request failed (HTTP " + convert(static_cast<int64>(http_code)) + "): " + errmsg, LL_ERROR);
			if (err != NULL)
			{
				*err = "The " + what + " request failed (HTTP " + convert(static_cast<int64>(http_code)) + ")"
					+ (errmsg.empty() ? std::string() : ": " + errmsg);
			}
			return false;
		}

		if (!parseJsonObject(body, root))
		{
			Server->Log("OpenID Connect: " + what + " response is not a JSON object", LL_ERROR);
			if (err != NULL)
			{
				*err = "The " + what + " response is not a JSON object";
			}
			return false;
		}

		return true;
	}

	std::string jsonString(const Json::Value& obj, const std::string& key)
	{
		if (!obj.isObject() || !obj.isMember(key) || !obj[key].isString())
		{
			return std::string();
		}
		return obj[key].asString();
	}

	bool discoverUncached(const SOIDCSettings& settings, const std::string& issuer, SOIDCProvider& provider, std::string& err)
	{
		str_map params;
		Json::Value config;
		if (!requestJson(issuer + "/.well-known/openid-configuration", params, config, "discovery", &err))
		{
			return false;
		}

		if (normalizeIssuer(jsonString(config, "issuer")) != issuer)
		{
			err = "The issuer in the provider configuration does not match the configured issuer";
			Server->Log("OpenID Connect: " + err, LL_ERROR);
			return false;
		}

		provider.authorization_endpoint = jsonString(config, "authorization_endpoint");
		provider.token_endpoint = jsonString(config, "token_endpoint");
		provider.userinfo_endpoint = jsonString(config, "userinfo_endpoint");

		if (!isAllowedUrl(provider.authorization_endpoint, settings)
			|| !isAllowedUrl(provider.token_endpoint, settings))
		{
			err = "The provider configuration has no valid authorization or token endpoint (https:// URLs required)";
			Server->Log("OpenID Connect: " + err, LL_ERROR);
			return false;
		}

		if (!provider.userinfo_endpoint.empty()
			&& !isAllowedUrl(provider.userinfo_endpoint, settings))
		{
			Server->Log("OpenID Connect: userinfo endpoint is not a https:// URL, not using it", LL_WARNING);
			provider.userinfo_endpoint.clear();
		}

		return true;
	}

	bool oidcClaimsValid(const Json::Value& claims, const SOIDCSettings& settings, const std::string& nonce, std::string& err)
	{
		if (!claims.isObject())
		{
			err = "ID token is not valid";
			return false;
		}

		if (jsonString(claims, "sub").empty())
		{
			err = "ID token has no subject (sub)";
			return false;
		}

		std::string iss = jsonString(claims, "iss");
		if (iss.empty() || normalizeIssuer(iss) != normalizeIssuer(settings.issuer))
		{
			err = "ID token was issued by a different issuer";
			return false;
		}

		bool aud_ok = false;
		if (claims.isMember("aud"))
		{
			const Json::Value& aud = claims["aud"];
			if (aud.isString())
			{
				aud_ok = aud.asString() == settings.client_id;
			}
			else if (aud.isArray())
			{
				for (Json::Value::ArrayIndex i = 0; i < aud.size(); ++i)
				{
					if (aud[i].isString() && aud[i].asString() == settings.client_id)
					{
						aud_ok = true;
					}
				}
			}
		}
		if (!aud_ok || settings.client_id.empty())
		{
			err = "ID token is not meant for this server (audience)";
			return false;
		}

		if (claims.isMember("azp")
			&& jsonString(claims, "azp") != settings.client_id)
		{
			err = "ID token is not meant for this server (authorized party)";
			return false;
		}

		if (!claims.isMember("exp") || !claims["exp"].isNumeric()
			|| claims["exp"].asDouble() <= static_cast<double>(std::time(NULL)))
		{
			err = "ID token is expired";
			return false;
		}

		if (nonce.empty() || !claims.isMember("nonce") || !claims["nonce"].isString()
			|| !constantTimeEquals(claims["nonce"].asString(), nonce))
		{
			err = "ID token does not belong to this login (nonce)";
			return false;
		}

		return true;
	}

	std::string oidcRights(const Json::Value& groups, const SOIDCSettings& settings)
	{
		std::vector<std::string> group_list;
		if (groups.isString())
		{
			group_list.push_back(groups.asString());
		}
		else if (groups.isArray())
		{
			for (Json::Value::ArrayIndex i = 0; i < groups.size(); ++i)
			{
				if (groups[i].isString())
				{
					group_list.push_back(groups[i].asString());
				}
			}
		}

		for (size_t i = 0; i < group_list.size(); ++i)
		{
			for (size_t j = 0; j < settings.group_rights_map.size(); ++j)
			{
				if (amatch(group_list[i].c_str(), settings.group_rights_map[j].first.c_str()))
				{
					return settings.group_rights_map[j].second;
				}
			}
		}

		return std::string();
	}

	//At least one domain=right pair, parsed like Helper::parseRightsString
	//(e.g. the mapping "admins==>all" gives "all", which are no rights at all)
	bool rightsValid(const std::string& rights)
	{
		std::vector<std::string> toks;
		Tokenize(rights, toks, ",");
		for (size_t i = 0; i < toks.size(); ++i)
		{
			if (!trim(getuntil("=", toks[i])).empty()
				&& !trim(getafter("=", toks[i])).empty())
			{
				return true;
			}
		}
		return false;
	}

	std::string autoClients(IDatabase* db, const std::string& username)
	{
		IQuery* q = db->Prepare("SELECT clientid FROM users_on_client WHERE username=?");
		q->Bind(strlower(username));
		db_results res = q->Read();
		q->Reset();

		std::string ret;
		for (size_t i = 0; i < res.size(); ++i)
		{
			if (!ret.empty()) ret += ",";
			ret += res[i]["clientid"];
		}
		return ret;
	}

	//File access tokens of the Windows account with the same name (not case sensitive)
	//and of its groups, as sent by the client with the file backups (like the LDAP login)
	std::string fileAccessTokens(IDatabase* db, const std::string& username)
	{
		IQuery* q = db->Prepare("SELECT token FROM user_tokens WHERE username=?");
		q->Bind(strlower(username));
		db_results res = q->Read();
		q->Reset();

		std::string ret;
		for (size_t i = 0; i < res.size(); ++i)
		{
			if (!ret.empty()) ret += ";";
			ret += res[i]["token"];
		}
		return ret;
	}

	std::string jsString(const std::string& str)
	{
		static const char hex[] = "0123456789abcdef";
		std::string ret = "\"";
		for (size_t i = 0; i < str.size(); ++i)
		{
			unsigned char ch = static_cast<unsigned char>(str[i]);
			if ((ch >= 'A' && ch <= 'Z')
				|| (ch >= 'a' && ch <= 'z')
				|| (ch >= '0' && ch <= '9'))
			{
				ret += static_cast<char>(ch);
			}
			else
			{
				ret += "\\u00";
				ret += hex[ch >> 4];
				ret += hex[ch & 0x0F];
			}
		}
		ret += "\"";
		return ret;
	}

	std::string safeErrorCode(const std::string& code)
	{
		std::string ret;
		for (size_t i = 0; i < code.size() && i < 64; ++i)
		{
			char ch = code[i];
			if ((ch >= 'A' && ch <= 'Z')
				|| (ch >= 'a' && ch <= 'z')
				|| (ch >= '0' && ch <= '9')
				|| ch == '_' || ch == '-' || ch == '.')
			{
				ret += ch;
			}
		}
		return ret;
	}

	void writeCallbackPage(THREAD_ID tid, const std::string& ui, const std::string& session,
		const std::string& expected_state, const std::string& error)
	{
		const bool www2 = ui == "www2";
		const std::string target = www2 ? "./www2/" : "./";

		std::string page = "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>UrBackup</title></head><body>\n";
		if (!session.empty())
		{
			//Login CSRF protection: only store the session if this browser started
			//the login (the web interface stores the state of oidc_start)
			page += "<p id=\"oidc_error\" hidden>Login failed: the login was not started in this browser.</p>\n";
			page += "<p id=\"oidc_back\" hidden><a href=\"" + EscapeHTML(target) + "\">Back to the login</a></p>\n";
			page += "<script>\n";
			page += "var started = null;\n";
			page += "try { started = sessionStorage.getItem(\"urbackup_oidc_state\"); sessionStorage.removeItem(\"urbackup_oidc_state\"); } catch (e) {}\n";
			page += "if (started !== null && started === " + jsString(expected_state) + ") {\n";
			if (www2)
			{
				page += "localStorage.setItem(\"ses\", " + jsString(session) + ");\n";
			}
			else
			{
				page += "sessionStorage.setItem(\"urbackup_session\", " + jsString(session) + ");\n";
			}
			page += "location.replace(\"" + target + "\");\n";
			page += "} else {\n";
			page += "document.getElementById(\"oidc_error\").hidden = false;\n";
			page += "document.getElementById(\"oidc_back\").hidden = false;\n";
			page += "}\n";
			page += "</script>\n";
			page += "<noscript><p>JavaScript is required.</p></noscript>\n";
		}
		else
		{
			page += "<script>try { sessionStorage.removeItem(\"urbackup_oidc_state\"); } catch (e) {}</script>\n";
			page += "<p id=\"oidc_error\">Login failed: " + EscapeHTML(error) + "</p>\n";
			page += "<p><a href=\"" + EscapeHTML(target) + "\">Back to the login</a></p>\n";
		}
		page += "</body></html>\n";

		Server->setContentType(tid, "text/html; charset=utf-8");
		Server->Write(tid, page);
	}

	struct SOIDCLoginResult
	{
		SOIDCLoginResult()
			: rate_limit(true), ui("classic")
		{}

		std::string error;
		bool rate_limit;
		std::string ui;
		std::string username;
		std::string sub;
		std::string session;
		//<transit session>.<state>, as returned by oidc_start: the page only stores
		//the session if the browser started the login with this state
		std::string expected_state;
	};

	void oidcLogin(Helper& helper, str_map& GET, str_map& PARAMS, str_map& ses_post, THREAD_ID tid, SOIDCLoginResult& result)
	{
		//Take the transit session (single use): it is always removed
		std::string state = GET["state"];
		size_t dot = state.find('.');
		std::string transit_ses;
		std::string state_rand;
		if (dot != std::string::npos)
		{
			transit_ses = state.substr(0, dot);
			state_rand = state.substr(dot + 1);
		}

		std::string stored_state;
		std::string nonce;
		std::string verifier;
		int64 created = 0;
		bool has_transit = false;
		if (!transit_ses.empty())
		{
			ses_post["ses"] = transit_ses;
			helper.update(tid, &ses_post, &PARAMS);
			SUser* transit = helper.getSession();
			if (transit != NULL
				&& transit->id == SESSION_ID_INVALID
				&& transit->mStr.find("oidc_state") != transit->mStr.end())
			{
				has_transit = true;
				stored_state = transit->mStr["oidc_state"];
				nonce = transit->mStr["oidc_nonce"];
				verifier = transit->mStr["oidc_verifier"];
				created = watoi64(transit->mStr["oidc_created"]);
				result.ui = transit->mStr["oidc_ui"] == "www2" ? "www2" : "classic";
				transit->mStr.erase("oidc_state");
				transit->mStr.erase("oidc_nonce");
				transit->mStr.erase("oidc_verifier");
				transit->mStr.erase("oidc_ui");
				transit->mStr.erase("oidc_created");
			}
			helper.releaseAll();
			ses_post.erase("ses");
			if (has_transit)
			{
				Server->getSessionMgr()->RemoveSession(transit_ses);
			}
		}

		int64 now = Server->getTimeSeconds();
		if (!has_transit || stored_state.empty()
			|| !constantTimeEquals(stored_state, state_rand)
			|| created <= 0 || now < created || now - created > oidc_transit_max_age_s)
		{
			result.error = "The login request is not valid or has expired. Please try again.";
			return;
		}

		result.expected_state = transit_ses + "." + stored_state;

		if (GET.find("error") != GET.end())
		{
			result.rate_limit = false;
			result.error = "The OpenID Connect provider reported an error: " + safeErrorCode(GET["error"]);
			return;
		}

		if (Helper::rateLimited(helper.remoteAddr()))
		{
			result.rate_limit = false;
			result.error = "Too many failed logins. Please try again later.";
			return;
		}

		ServerSettings server_settings(helper.getDatabase());
		SOIDCSettings settings = server_settings.getOIDCSettings();

		if (!settings.login_enabled)
		{
			result.error = "OpenID Connect login is not enabled";
			return;
		}

		if (url_fak == NULL)
		{
			result.error = "URL module not loaded";
			return;
		}

		std::string code = GET["code"];
		if (code.empty())
		{
			result.error = "The OpenID Connect provider did not return an authorization code";
			return;
		}

		SOIDCProvider provider;
		std::string discover_err;
		if (!oidcDiscover(settings, provider, discover_err, true))
		{
			result.error = "The OpenID Connect provider is not reachable or not valid";
			return;
		}

		Json::Value token_response;
		{
			str_map params;
			params["method"] = "post";
			params["content_type"] = "application/x-www-form-urlencoded";
			params["postdata"] = "grant_type=authorization_code"
				"&code=" + urlEncode(code) +
				"&redirect_uri=" + urlEncode(settings.redirect_uri) +
				"&client_id=" + urlEncode(settings.client_id) +
				"&client_secret=" + urlEncode(settings.client_secret) +
				"&code_verifier=" + urlEncode(verifier);
			if (!requestJson(provider.token_endpoint, params, token_response, "token"))
			{
				result.error = "The authorization code could not be exchanged for a token";
				return;
			}
		}

		//Only the ID token of the direct token endpoint response is used
		std::string id_token = jsonString(token_response, "id_token");
		size_t dot1 = id_token.find('.');
		size_t dot2 = dot1 == std::string::npos ? std::string::npos : id_token.find('.', dot1 + 1);
		std::string payload;
		Json::Value claims;
		if (dot2 == std::string::npos
			|| id_token.find('.', dot2 + 1) != std::string::npos
			|| !base64urlDecode(id_token.substr(dot1 + 1, dot2 - dot1 - 1), payload)
			|| !parseJsonObject(payload, claims))
		{
			result.error = "The OpenID Connect provider did not return a valid ID token";
			return;
		}

		std::string claims_err;
		if (!oidcClaimsValid(claims, settings, nonce, claims_err))
		{
			result.error = claims_err;
			return;
		}

		result.sub = jsonString(claims, "sub");
		std::string username = jsonString(claims, settings.username_claim);
		Json::Value groups;
		if (claims.isMember(settings.groups_claim))
		{
			groups = claims[settings.groups_claim];
		}

		std::string access_token = jsonString(token_response, "access_token");
		if ((username.empty() || groups.isNull())
			&& !provider.userinfo_endpoint.empty()
			&& !access_token.empty())
		{
			str_map params;
			params["addheader1"] = "Authorization: Bearer " + access_token;
			Json::Value userinfo;
			if (requestJson(provider.userinfo_endpoint, params, userinfo, "userinfo"))
			{
				if (jsonString(userinfo, "sub") != result.sub)
				{
					result.error = "The user info does not belong to the user of the ID token";
					return;
				}

				if (username.empty())
				{
					username = jsonString(userinfo, settings.username_claim);
				}
				if (groups.isNull() && userinfo.isMember(settings.groups_claim))
				{
					groups = userinfo[settings.groups_claim];
				}
			}
		}

		//The user did authenticate at the provider, but may not log in here:
		//not a guessing attempt, not counted towards the failed login rate limit
		if (username.empty())
		{
			result.rate_limit = false;
			result.error = "The OpenID Connect provider did not return a user name";
			return;
		}

		result.username = username;

		std::string rights = oidcRights(groups, settings);
		if (rights.empty())
		{
			result.rate_limit = false;
			result.error = "The user has no rights on this server";
			return;
		}

		if (!rightsValid(rights))
		{
			Server->Log("OpenID Connect: the group to rights mapping gives the rights \"" + logSafe(rights) + "\", which are not valid (expected domain=right pairs, e.g. all=all)", LL_ERROR);
			result.rate_limit = false;
			result.error = "The rights of the user's group are not valid. Please check the group to rights mapping.";
			return;
		}

		if (rights.find("{AUTOCLIENTS}") != std::string::npos)
		{
			rights = greplace("{AUTOCLIENTS}", autoClients(helper.getDatabase(), username), rights);
		}

		//New session, never part of a URL
		std::string ses = helper.generateSession(username);
		ses_post["ses"] = ses;
		helper.update(tid, &ses_post, &PARAMS);
		SUser* session = helper.getSession();
		if (session == NULL)
		{
			result.rate_limit = false;
			result.error = "Could not create a session";
			return;
		}

		session->mStr["login"] = "ok";
		session->mStr["username"] = username;
		session->mStr["ldap_rights"] = rights;
		session->id = SESSION_ID_TOKEN_AUTH;

		std::string fileaccesstokens = fileAccessTokens(helper.getDatabase(), username);
		if (!fileaccesstokens.empty())
		{
			session->mStr["fileaccesstokens"] = fileaccesstokens;
		}

		result.session = ses;
	}
}

void oidc_init_mutex()
{
	discovery_cache_mutex = Server->createMutex();
}

bool oidcDiscover(const SOIDCSettings& settings, SOIDCProvider& provider, std::string& err, bool use_cache)
{
	if (url_fak == NULL)
	{
		err = "URL module not loaded";
		return false;
	}

	std::string issuer = normalizeIssuer(settings.issuer);
	if (issuer.empty())
	{
		err = "No issuer set";
		return false;
	}

	if (!isAllowedUrl(issuer, settings))
	{
		err = "The issuer has to be a https:// URL (http:// only with oidc_allow_insecure_http)";
		Server->Log("OpenID Connect: " + err, LL_ERROR);
		return false;
	}

	//The checks of the endpoints depend on allow_insecure_http
	std::string cache_key = issuer + (settings.allow_insecure_http ? " insecure" : "");

	if (use_cache && discovery_cache_mutex != NULL)
	{
		IScopedLock lock(discovery_cache_mutex);
		int64 now = Server->getTimeMS();
		for (std::map<std::string, SOIDCCachedProvider>::iterator it = discovery_cache.begin();
			it != discovery_cache.end();)
		{
			if (now - it->second.time_ms > oidc_discovery_cache_ms
				|| now < it->second.time_ms)
			{
				discovery_cache.erase(it++);
			}
			else
			{
				++it;
			}
		}

		std::map<std::string, SOIDCCachedProvider>::iterator it = discovery_cache.find(cache_key);
		if (it != discovery_cache.end())
		{
			provider = it->second.provider;
			return true;
		}
	}

	if (!discoverUncached(settings, issuer, provider, err))
	{
		return false;
	}

	if (use_cache && discovery_cache_mutex != NULL)
	{
		IScopedLock lock(discovery_cache_mutex);
		SOIDCCachedProvider cached;
		cached.provider = provider;
		cached.time_ms = Server->getTimeMS();
		discovery_cache[cache_key] = cached;
	}

	return true;
}

ACTION_IMPL(oidc_start)
{
	//Never use a session given by the client
	str_map ses_post;
	Helper helper(tid, &ses_post, &PARAMS);
	JSON::Object ret;

	ServerSettings server_settings(helper.getDatabase());
	SOIDCSettings settings = server_settings.getOIDCSettings();

	SOIDCProvider provider;
	std::string discover_err;
	if (!settings.login_enabled)
	{
		ret.set("error", "OpenID Connect login is not enabled");
	}
	else if (Helper::rateLimited(helper.remoteAddr()))
	{
		ret.set("error", "Too many failed logins. Please try again later.");
	}
	else if (url_fak == NULL || crypto_fak == NULL)
	{
		ret.set("error", "URL or crypto module not loaded");
	}
	else if (!oidcDiscover(settings, provider, discover_err, true))
	{
		ret.set("error", "The OpenID Connect provider is not reachable or not valid");
	}
	else
	{
		std::string state = randomBase64url();
		std::string nonce = randomBase64url();
		std::string verifier = randomBase64url();
		std::string challenge = base64url(crypto_fak->sha256Binary(verifier));

		std::string ses = helper.generateSession("anonymous");
		ses_post["ses"] = ses;
		helper.update(tid, &ses_post, &PARAMS);
		SUser* session = helper.getSession();
		if (session == NULL)
		{
			ret.set("error", "Could not create a session");
		}
		else
		{
			session->mStr["oidc_state"] = state;
			session->mStr["oidc_nonce"] = nonce;
			session->mStr["oidc_verifier"] = verifier;
			session->mStr["oidc_ui"] = POST["ui"] == "www2" ? "www2" : "classic";
			session->mStr["oidc_created"] = convert(Server->getTimeSeconds());

			std::string url = provider.authorization_endpoint;
			url += url.find('?') == std::string::npos ? "?" : "&";
			url += "response_type=code"
				"&client_id=" + urlEncode(settings.client_id) +
				"&redirect_uri=" + urlEncode(settings.redirect_uri) +
				"&scope=" + urlEncode(settings.scopes) +
				"&state=" + urlEncode(ses + "." + state) +
				"&nonce=" + urlEncode(nonce) +
				"&code_challenge=" + urlEncode(challenge) +
				"&code_challenge_method=S256";

			ret.set("url", url);
			//The web interface keeps it in sessionStorage["urbackup_oidc_state"], see oidc_callback
			ret.set("state", ses + "." + state);
		}
	}

	Server->addHeader(tid, "Cache-Control: no-store");
	helper.Write(ret.stringify(false));
}

ACTION_IMPL(oidc_callback)
{
	//Never use a session given by the client
	str_map ses_post;
	Helper helper(tid, &ses_post, &PARAMS);

	Server->addHeader(tid, "Cache-Control: no-store");
	Server->addHeader(tid, "Referrer-Policy: no-referrer");

	SOIDCLoginResult result;
	oidcLogin(helper, GET, PARAMS, ses_post, tid, result);

	if (result.session.empty())
	{
		Server->Log("OpenID Connect login failed for user \"" + logSafe(result.username) + "\" (sub \"" + logSafe(result.sub) + "\"): " + result.error, LL_WARNING);
		logFailedLogin(helper, PARAMS, result.username, LoginMethod_OIDC);
		if (result.rate_limit)
		{
			Helper::addToRateLimit(helper.remoteAddr());
		}
	}
	else
	{
		Server->Log("OpenID Connect login of user \"" + logSafe(result.username) + "\" (sub \"" + logSafe(result.sub) + "\")", LL_INFO);
		logSuccessfulLogin(helper, PARAMS, result.username, LoginMethod_OIDC);
	}

	writeCallbackPage(tid, result.ui, result.session, result.expected_state, result.error);
}

#endif //CLIENT_ONLY
