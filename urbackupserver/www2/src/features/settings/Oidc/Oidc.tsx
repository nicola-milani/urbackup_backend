import { useRef, useState } from "react";

import { Banner } from "../../../components/Banner/Banner";
import { useOidc } from "./useOidc";
import { FormCard, FormContainer } from "../Form/Form";
import { oidcFormSchema, oidcFields, type OidcSettingsKey } from "./oidcForm";
import { FormSection } from "../Form/FormSection";
import { getInitialFormState } from "../Form/utils";
import { CheckProvider } from "./CheckProvider";

export function Oidc() {
  const { settings, handleSubmit, checkProvider } = useOidc();

  const [initialFormState] = useState(() =>
    getInitialFormState<OidcSettingsKey>(oidcFields, settings),
  );

  const formRef = useRef<HTMLDivElement>(null);

  // Issuer as currently typed into the form, saved or not
  const getIssuer = () => {
    const form = formRef.current?.querySelector("form");
    if (!form) return "";
    return String(new FormData(form).get("oidc_issuer") ?? "");
  };

  return (
    <FormContainer>
      <h1>OpenID Connect</h1>

      <Banner />

      <div ref={formRef}>
        <FormCard>
          <FormSection
            fields={oidcFields}
            schema={oidcFormSchema}
            initialFormState={initialFormState}
            onSubmit={handleSubmit}
          />
        </FormCard>
      </div>

      <CheckProvider getIssuer={getIssuer} onSubmit={checkProvider} />
    </FormContainer>
  );
}
