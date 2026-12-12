#pragma once

#include <string>

struct SOIDCSettings;

struct SOIDCProvider
{
	std::string authorization_endpoint;
	std::string token_endpoint;
	std::string userinfo_endpoint;
};

void oidc_init_mutex();

/*
* Reads the provider configuration of settings.issuer (no redirects, with
* timeout) and checks that its issuer matches and that the endpoints are
* https:// URLs (http:// only with oidc_allow_insecure_http).
* With use_cache the result is cached per issuer for a few minutes; without it
* the cache is neither read nor written (e.g. to check an unsaved issuer).
* On failure err is a text for the user.
*/
bool oidcDiscover(const SOIDCSettings& settings, SOIDCProvider& provider, std::string& err, bool use_cache);
