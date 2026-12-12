import { FormEvent, useState } from "react";
import { urbackupServer } from "../App";
import { Field, MessageBar, MessageBarBody } from "@fluentui/react-components";
import { Button, Input, Spinner } from "@fluentui/react-components";
import {
  useMutation,
  useQuery,
  useQueryClient,
  useSuspenseQuery,
} from "@tanstack/react-query";
import {
  LoginResult,
  PasswordWrongError,
  SessionNotFoundError,
  UsernameNotFoundError,
  UsernameOrPasswordWrongError,
} from "../api/urbackupserver";
import { Trans, t } from "@lingui/macro";
import { Navigate, useLocation, useNavigate } from "react-router-dom";
import { SwitchToClassic } from "../components/SwitchToClassic";

export function getSessionFromLocalStorage(): string {
  if (!window.localStorage) return "";
  return localStorage.getItem("ses") ?? "";
}

export function saveSessionToLocalStorage(session: string) {
  if (!window.localStorage) return;
  localStorage.setItem("ses", session);
}

async function handleLogin(session?: string) {
  if (session) {
    saveSessionToLocalStorage(session);
  }
}

export const useUser = () => {
  const queryClient = useQueryClient();

  const { data } = useSuspenseQuery({
    queryKey: ["user"],
    queryFn: async (): Promise<Partial<LoginResult> | null> => {
      try {
        const session = getSessionFromLocalStorage();

        if (session) {
          // Check if session is valid by making a request that every user
          // may make (a request needing settings rights is refused for e.g.
          // users that only see the status, which are not logged out then).
          // This will throw SessionNotFoundError if you need to login as a user.
          // Anon login will not work if a user exists.
          const resp = await urbackupServer.checkSession();

          return {
            session,
            username: resp.username,
          };
        }

        // Do anonymouse login if no session saved
        const anonLogin = await urbackupServer.anonymousLogin();

        if (!anonLogin.success) {
          return null;
        }
        return anonLogin;
      } catch (error) {
        if (error instanceof SessionNotFoundError) {
          saveSessionToLocalStorage("");
        }
        return null;
      }
    },
  });

  const login = useMutation({
    mutationFn: async ({
      username,
      password,
      ldapLogin,
    }: {
      username: string;
      password: string;
      ldapLogin: boolean;
    }) => {
      const loginRes = await urbackupServer.login(
        username,
        password,
        ldapLogin,
      );
      return loginRes;
    },
    onSuccess: async (data) => {
      await handleLogin(data.session);
      return queryClient.invalidateQueries({
        queryKey: ["user"],
      });
    },
  });

  return {
    user: data,
    session: data?.session,
    // Empty without users (anonymous admin)
    username: data?.username,
    login,
  };
};

// Separate from useUser, as observing the "user" query refetches it, which
// would replace the session right before logging out
export const useLogout = () => {
  const queryClient = useQueryClient();

  return useMutation({
    mutationFn: () => urbackupServer.logout(),
    onSettled: () => {
      saveSessionToLocalStorage("");
      // Drop everything fetched with the old session
      queryClient.clear();
    },
  });
};

const Login = () => {
  const [username, setUsername] = useState("");
  const [password, setPassword] = useState("");
  const [isLoading, setLoading] = useState(false);
  const [usernameValidationMessage, setUsernameValidationMessage] =
    useState("");
  const [passwordValidationMessage, setPasswordValidationMessage] =
    useState("");
  const [loginValidationMessage, setLoginValidationMessage] = useState("");

  const navigate = useNavigate();
  const { state: locationState } = useLocation();

  const { user, login } = useUser();

  // "user" is null while a user has to log in, so ask the server whether
  // OpenID Connect login is offered
  const { data: oidcEnabled } = useQuery({
    queryKey: ["oidc-enabled"],
    queryFn: async () => {
      const anon = await urbackupServer.anonymousLogin();
      return !!anon.oidc_enabled;
    },
    enabled: !user,
    retry: false,
    staleTime: 0,
  });
  const [oidcStarting, setOidcStarting] = useState(false);

  const handleOidcLogin = async () => {
    resetFormValidationMessages();
    setOidcStarting(true);
    try {
      // Stores the state in sessionStorage, then the provider takes over
      // in this tab and the server callback returns the session
      window.location.href = await urbackupServer.oidcStart("www2");
    } catch (error) {
      setOidcStarting(false);
      setLoginValidationMessage(
        `OpenID Connect login could not be started: ${
          error instanceof Error ? error.message : String(error)
        }`,
      );
    }
  };

  const resetFormValidationMessages = () => {
    setUsernameValidationMessage("");
    setPasswordValidationMessage("");
    setLoginValidationMessage("");
  };

  const handleSubmitInt = async () => {
    const initres = user;
    if (typeof initres == "undefined") throw TypeError;

    if (!username) {
      setUsernameValidationMessage("Username is empty");
      return;
    }

    // "user" is null while a user has to log in, so it does not say whether
    // LDAP login is enabled. Ask the server.
    const { ldap_enabled } = await urbackupServer.anonymousLogin();

    login.mutate(
      { username, password, ldapLogin: ldap_enabled ?? false },
      {
        onError: (error) => {
          resetFormValidationMessages();
          if (error instanceof UsernameNotFoundError) {
            setUsernameValidationMessage("User not found on server");
          } else if (error instanceof UsernameOrPasswordWrongError) {
            setLoginValidationMessage("Incorrect username or password");
          } else if (error instanceof PasswordWrongError) {
            setPasswordValidationMessage("Password wrong");
          } else {
            throw error;
          }
        },
        onSuccess: async () => {
          await navigate(locationState?.pathname ?? "/status");
        },
      },
    );
  };

  const handleSubmit = async (e: FormEvent<HTMLFormElement>) => {
    e.preventDefault();
    setLoading(true);
    try {
      await handleSubmitInt();
    } finally {
      setLoading(false);
    }
  };

  if (user) {
    return <Navigate to={locationState?.pathname ?? "/"} replace />;
  }

  return (
    <div
      className="flow"
      style={{
        display: "grid",
        placeContent: "center",
        minHeight: "100vh",
        height: "100%",
      }}
    >
      <div className="flow">
        <h1>
          <Trans>Login</Trans>
        </h1>
        {loginValidationMessage && (
          <MessageBar intent="error">
            <MessageBarBody>{loginValidationMessage}</MessageBarBody>
          </MessageBar>
        )}
      </div>
      <form
        onSubmit={handleSubmit}
        className="flow"
        style={{
          width: "32ch",
        }}
      >
        <div className="flow">
          <Field
            label={t`Username`}
            required
            validationMessage={usernameValidationMessage}
          >
            <Input
              id="username"
              value={username}
              onChange={(e) => {
                setUsername(e.target.value);
              }}
            />
          </Field>
          <Field
            label={t`Password`}
            required
            validationMessage={passwordValidationMessage}
          >
            <Input
              id="password"
              type="password"
              value={password}
              onChange={(e) => {
                setPassword(e.target.value);
              }}
            />
          </Field>
        </div>
        <div className="flow-xl">
          {isLoading && <Spinner label={t`Logging in...`} />}
          {!isLoading && (
            <Button appearance="primary" type="submit">
              Log in
            </Button>
          )}
        </div>
        {oidcEnabled && (
          <Button
            type="button"
            id="oidc-login"
            disabled={oidcStarting}
            onClick={() => void handleOidcLogin()}
          >
            Log in with SSO
          </Button>
        )}
      </form>
      <div>
        <SwitchToClassic />
      </div>
    </div>
  );
};

export default Login;
