import {
  useMutation,
  useQueryClient,
  useSuspenseQuery,
} from "@tanstack/react-query";

import type {
  OidcCheckResult,
  OidcSettingsVals,
} from "../../../api/urbackupserver";
import { urbackupServer } from "../../../App";
import {
  addMessage,
  clearMessages,
} from "../../../components/Banner/messageStore";

const QUERY_KEY = ["settings", "oidc"];

export function useOidc() {
  const queryClient = useQueryClient();

  const {
    data: { settings },
  } = useSuspenseQuery({
    queryKey: QUERY_KEY,
    queryFn: urbackupServer.getOidcSettings,
  });

  const mutation = useMutation({
    mutationFn: ({ settings }: { settings: OidcSettingsVals }) =>
      urbackupServer.saveOidcSettings(settings),
    onSuccess: () => {
      return queryClient.invalidateQueries({ queryKey: QUERY_KEY });
    },
  });

  const checkMutation = useMutation({
    mutationFn: ({ issuer }: { issuer: string }) =>
      urbackupServer.checkOidcProvider(issuer),
  });

  const handleSubmit = (settings: OidcSettingsVals) => {
    mutation.mutate(
      { settings },
      {
        onError: () => {
          clearMessages();
          addMessage({ intent: "error", text: "Failed to save settings." });
        },
        onSuccess: () => {
          clearMessages();
          addMessage({
            intent: "success",
            text: "Saved settings successfully.",
          });
        },
      },
    );
  };

  const checkProvider = (
    issuer: string,
    mutationOptions: {
      onError: (e: Error) => void;
      onSuccess: (data: OidcCheckResult) => void;
    },
  ) => {
    checkMutation.mutate({ issuer }, mutationOptions);
  };

  return { settings, handleSubmit, checkProvider };
}
