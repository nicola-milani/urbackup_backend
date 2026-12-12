import { useState } from "react";
import { Button } from "@fluentui/react-components";

import type { OidcCheckResult } from "../../../api/urbackupserver";
import { Message } from "../../../components/Banner/messageStore";
import { SingleBanner } from "../../../components/Banner/Banner";
import { FormCard } from "../Form/Form";

export function CheckProvider({
  getIssuer,
  onSubmit,
}: {
  // Current (possibly unsaved) issuer of the OIDC settings form
  getIssuer: () => string;
  onSubmit: (
    issuer: string,
    mutationOptions: {
      onError: (e: Error) => void;
      onSuccess: (data: OidcCheckResult) => void;
    },
  ) => void;
}) {
  const [feedback, setFeedback] = useState<Omit<Message, "id"> | null>(null);

  const handleClick = () => {
    const issuer = getIssuer().trim();
    if (!issuer) {
      setFeedback({ intent: "error", text: "Please enter an issuer URL first." });
      return;
    }

    onSubmit(issuer, {
      onError: (e) =>
        setFeedback({
          intent: "error",
          text: e.message,
          title: "Provider check failed.",
        }),
      onSuccess: (data) => {
        if (data?.error !== undefined) {
          setFeedback({
            intent: "error",
            text: "You do not have the rights to check the provider.",
            title: "Provider check failed.",
          });
        } else if (data?.oidc_check !== "ok") {
          setFeedback({
            intent: "error",
            text: data?.oidc_check ?? "unknown",
            title: "Provider check failed.",
          });
        } else {
          setFeedback({
            intent: "success",
            text: "The provider answered with a valid configuration.",
            title: "Provider check successful.",
          });
        }
      },
    });
  };

  return (
    <section className="flow">
      {feedback && (
        <SingleBanner message={feedback} onClick={() => setFeedback(null)} />
      )}
      <FormCard>
        <div className="flow flow-xs">
          <p>
            Check the issuer above. It is not saved by the check.
          </p>
          <div>
            <Button type="button" onClick={handleClick}>
              Check provider
            </Button>
          </div>
        </div>
      </FormCard>
    </section>
  );
}
