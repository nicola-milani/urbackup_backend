import { z } from "zod/v4-mini";

import type { OidcSettingsVals } from "../../../api/urbackupserver";
import type { BaseField, Field } from "../Form/types";

export type OidcSettingsKey = keyof OidcSettingsVals;

export const OIDC_LABELS: Record<OidcSettingsKey, string> = {
  oidc_login_enabled: "Enable logins via OpenID Connect",
  oidc_login_default: "Use OpenID Connect as the default login method",
  oidc_issuer: "Issuer URL",
  oidc_client_id: "Client ID",
  oidc_client_secret: "Client secret",
  oidc_redirect_uri: "Redirect URI",
  oidc_scopes: "Scopes",
  oidc_username_claim: "User name claim",
  oidc_groups_claim: "Groups claim",
  oidc_group_rights_map: "Group rights map",
};

export const oidcFormSchema = z.object({
  oidc_login_enabled: z.stringbool({ falsy: [""] }),
  oidc_login_default: z.stringbool({ falsy: [""] }),
  oidc_issuer: z.string(),
  oidc_client_id: z.string(),
  oidc_client_secret: z.string(),
  oidc_redirect_uri: z.string(),
  oidc_scopes: z.string(),
  oidc_username_claim: z.string(),
  oidc_groups_claim: z.string(),
  oidc_group_rights_map: z.string(),
});

const baseOidcFields: BaseField<OidcSettingsKey>[] = [
  { name: "oidc_login_enabled", type: "checkbox" },
  { name: "oidc_login_default", type: "checkbox" },
  {
    name: "oidc_issuer",
    type: "text",
    inputProps: { "data-field-width": "max" },
  },
  { name: "oidc_client_id", type: "text" },
  {
    name: "oidc_client_secret",
    type: "password",
    hint: "Shown as **** if a secret is set. Leave it unchanged to keep it. Sent to the token endpoint in the request body (client_secret_post, the only supported client authentication method).",
    inputProps: { autoComplete: "new-password", "data-field-width": "max" },
  },
  {
    name: "oidc_redirect_uri",
    type: "text",
    inputProps: { "data-field-width": "max" },
  },
  { name: "oidc_scopes", type: "text" },
  { name: "oidc_username_claim", type: "text" },
  { name: "oidc_groups_claim", type: "text" },
  {
    name: "oidc_group_rights_map",
    type: "text",
    inputProps: { "data-field-width": "max" },
  },
];

export const oidcFields: Field<OidcSettingsKey>[] = baseOidcFields.map((f) => ({
  ...f,
  label: OIDC_LABELS[f.name],
}));
