import { FormEvent, useEffect, useRef, useState } from "react";
import { urbackupServer } from "../App";
import {
  Button,
  Card,
  Divider,
  Field,
  Input,
  MessageBar,
  MessageBarBody,
  Spinner,
  Text,
  tokens,
} from "@fluentui/react-components";
import {
  BuildingRegular,
  ChevronDownRegular,
  EyeOffRegular,
  EyeRegular,
} from "@fluentui/react-icons";
import logoImage from "../assets/urbackup.png";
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

function toOidcInfo(anon: Partial<LoginResult>) {
  return {
    enabled: !!anon.oidc_enabled,
    // Server sends it only if OIDC is enabled and set as the default
    isDefault: !!anon.oidc_enabled && !!anon.oidc_default,
  };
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
          // A login is needed: the reply already tells whether SSO is offered
          queryClient.setQueryData(["oidc-enabled"], toOidcInfo(anonLogin));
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
  const { data: oidcInfo, isPending: oidcPending } = useQuery({
    queryKey: ["oidc-enabled"],
    queryFn: async () => toOidcInfo(await urbackupServer.anonymousLogin()),
    enabled: !user,
    retry: false,
    staleTime: 0,
  });
  const oidcEnabled = !!oidcInfo?.enabled;
  const oidcDefault = !!oidcInfo?.isDefault;
  // Stays open after a failed login
  const [showLocal, setShowLocal] = useState(false);
  const usernameRef = useRef<HTMLInputElement>(null);
  const [showPassword, setShowPassword] = useState(false);
  useEffect(() => {
    // Revealed by "Other sign-in options": continue there
    if (showLocal) usernameRef.current?.focus();
  }, [showLocal]);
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

  const localVisible = !oidcDefault || showLocal;

  const subtitle = oidcPending
    ? ""
    : !oidcEnabled
      ? t`Use your credentials.`
      : oidcDefault
        ? t`Use your SSO account.`
        : t`Use your SSO account or your credentials.`;

  const ssoButton = (
    <Button
      appearance="primary"
      size="large"
      type="button"
      id="oidc-login"
      icon={<BuildingRegular />}
      disabled={oidcStarting}
      onClick={() => void handleOidcLogin()}
      style={{ width: "100%" }}
      // Keyboard users start at the SSO button, the first choice
      autoFocus
    >
      <Trans>Log in with SSO</Trans>
    </Button>
  );

  return (
    <div
      className="flow"
      style={{
        display: "grid",
        placeContent: "center",
        justifyItems: "center",
        minHeight: "100vh",
        height: "100%",
      }}
    >
      <Card
        style={{
          width: "min(26rem, calc(100vw - 2rem))",
          padding: tokens.spacingVerticalXXL,
          gap: tokens.spacingVerticalL,
        }}
      >
        <div
          style={{
            display: "flex",
            alignItems: "center",
            gap: tokens.spacingHorizontalS,
          }}
        >
          <img src={logoImage} alt="" style={{ height: "1.5rem" }} />
          <Text weight="semibold">UrBackup</Text>
        </div>
        <div>
          <Text as="h1" size={800} weight="semibold" block>
            <Trans>Log in</Trans>
          </Text>
          <Text style={{ color: tokens.colorNeutralForeground3 }}>
            {subtitle}
          </Text>
        </div>
        {loginValidationMessage && (
          <MessageBar intent="error">
            <MessageBarBody>{loginValidationMessage}</MessageBarBody>
          </MessageBar>
        )}
        {oidcPending && <Spinner />}
        {oidcEnabled && ssoButton}
        {oidcDefault && !showLocal && (
          <Button
            type="button"
            appearance="transparent"
            icon={<ChevronDownRegular />}
            iconPosition="after"
            onClick={() => {
              setShowLocal(true);
            }}
            style={{ alignSelf: "center" }}
          >
            <Trans>Other sign-in options</Trans>
          </Button>
        )}
        {oidcEnabled && localVisible && (
          <Divider>
            <Trans>or with username</Trans>
          </Divider>
        )}
        {!oidcPending && localVisible && (
          <form
            onSubmit={handleSubmit}
            style={{
              display: "flex",
              flexDirection: "column",
              gap: tokens.spacingVerticalM,
            }}
          >
            <Field
              label={t`Username`}
              required
              validationMessage={usernameValidationMessage}
            >
              <Input
                id="username"
                ref={usernameRef}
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
                type={showPassword ? "text" : "password"}
                value={password}
                onChange={(e) => {
                  setPassword(e.target.value);
                }}
                contentAfter={
                  <Button
                    type="button"
                    appearance="transparent"
                    size="small"
                    aria-label={
                      showPassword ? t`Hide password` : t`Show password`
                    }
                    icon={showPassword ? <EyeOffRegular /> : <EyeRegular />}
                    onClick={() => {
                      setShowPassword(!showPassword);
                    }}
                  />
                }
              />
            </Field>
            {isLoading && <Spinner label={t`Logging in...`} />}
            {!isLoading && (
              <Button
                appearance={oidcEnabled ? "outline" : "primary"}
                type="submit"
                style={{ width: "100%" }}
              >
                <Trans>Log in</Trans>
              </Button>
            )}
          </form>
        )}
      </Card>
      <div>
        <SwitchToClassic />
      </div>
    </div>
  );
};

export default Login;
