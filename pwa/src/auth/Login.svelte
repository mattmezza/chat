<script>
  import { returnLocation } from "../../../assets/chat/navigation.js";
  import Stage from "./Stage.svelte";

  let {
    title, subtitle, workspace, notice, intent, action, email, invite, verify, reset, join,
    showForm, canJoin, openSignup, demo, ssoUrl, ssoLabel,
  } = $props();
  const requested = new URLSearchParams(location.search).get("next");
  const next = returnLocation(requested);
  const signingIn = $derived(intent === "login");
  const registering = $derived(intent === "register");
  const resetting = $derived(intent === "reset");
  const requestMail = $derived(intent.startsWith("request-"));
  let pending = $state("");
  let error = $state("");
  let confirmation = $state("");

  function joinLocation(input) {
    const value = input.trim();
    if (/^[0-9a-f]{64}$/.test(value)) return "/login?invite=" + value;
    const link = new URL(value, location.href);
    if (link.origin === location.origin && link.pathname === "/login") {
      const invite = link.searchParams.get("invite") || "";
      const workspace = link.searchParams.get("join") || "";
      if (/^[0-9a-f]{64}$/.test(invite)) return "/login?invite=" + invite;
      if (/^[0-9a-f]{10}$/.test(workspace)) return "/login?join=" + workspace;
    }
    throw Error("Enter a valid signup link or invitation code for this server.");
  }

  async function authenticate(operation, data) {
    const response = await fetch("/authenticate/" + operation, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(data),
    });
    if (!response.ok) {
      const payload = await response.json().catch(() => null);
      throw Error(payload?.error || "That request could not be completed. Try again.");
    }
    return response;
  }

  async function submit(event) {
    event.preventDefault();
    if (pending) return;
    const data = Object.fromEntries(new FormData(event.currentTarget));
    pending = "form";
    error = "";
    try {
      if (intent === "use-invite") {
        location.replace(joinLocation(data.code));
        return;
      }
      const response = await authenticate(intent, data);
      if (requestMail) {
        confirmation = intent === "request-reset"
          ? "If an account with that email address can reset its password, a link will arrive shortly."
          : "If that email address can join, a confirmation link will arrive shortly.";
      } else if (resetting) {
        location.replace("/login?updated=1");
      } else {
        location.replace(returnLocation(requested || response.headers.get("X-Chat-Joined")));
      }
    } catch (reason) {
      error = reason.message;
    } finally {
      pending = "";
    }
  }

  async function enterDemo() {
    if (pending) return;
    pending = "demo";
    error = "";
    try {
      await authenticate("demo-member", {});
      location.replace(next);
    } catch (reason) {
      error = reason.message;
    } finally {
      pending = "";
    }
  }

  function saveSsoReturn() {
    if (requested) {
      try { sessionStorage.setItem("chat-signin-return", next); } catch {}
    }
  }
</script>

{#snippet errorMessage()}
  <p id="login-error" class="form-error" role="alert" hidden={!error}>{error}</p>
{/snippet}

<main class="auth-shell">
  <section class="auth-main" aria-labelledby="auth-heading">
    <a class="auth-brand" href="/login">
      <img src="/assets/chat/brand-mark.png" width="36" height="36" alt="">
      <span>Super Simple Chat</span>
    </a>
    <div class="auth-card">
      <div class="auth-card-title">
        <p class="auth-workspace">{workspace}</p>
        <h1 id="auth-heading">{title}</h1>
        <p>{subtitle}</p>
      </div>
      {#if notice}<p class="auth-notice">{notice}</p>{/if}
      {#if showForm && !confirmation}
        <form class="auth-form" id="login-form" data-intent={intent} onsubmit={submit} aria-busy={pending === "form" || undefined}>
          {#if invite}<input type="hidden" name="invite" value={invite}>{/if}
          {#if verify}<input type="hidden" name="verify" value={verify}>{/if}
          {#if reset}<input type="hidden" name="reset" value={reset}>{/if}
          {#if join}<input type="hidden" name="join" value={join}>{/if}
          {#if intent === "use-invite"}
            <label>
              <span>Signup link or invitation code</span>
              <input name="code" required autocomplete="off" maxlength="600" spellcheck="false">
            </label>
          {:else}
            {#if registering}
              <label>
                <span>Full name</span>
                <input name="name" required autocomplete="name" maxlength="80">
              </label>
            {/if}
            {#if !resetting}
              <label>
                <span>Email address</span>
                <input name="email" type="email" value={email} required readonly={Boolean(email)} autocomplete="username"
                  inputmode={email ? undefined : "email"} maxlength={email ? undefined : 254}>
              </label>
            {/if}
            {#if !requestMail}
              <label>
                <span>{resetting ? "New password" : "Password"}</span>
                <input name="password" type="password" required
                  autocomplete={signingIn ? "current-password" : "new-password"}
                  minlength={signingIn ? undefined : 10} maxlength="256">
              </label>
              {#if resetting}
                <label>
                  <span>Confirm new password</span>
                  <input name="confirm" type="password" required autocomplete="new-password" minlength="10" maxlength="256">
                </label>
              {/if}
            {/if}
          {/if}
          {#if signingIn}
            <div class="auth-form-meta"><a href="/login?view=forgot">Forgot your password?</a></div>
          {/if}
          {@render errorMessage()}
          <button type="submit" class="primary auth-submit" disabled={Boolean(pending)}>
            <span>{action}</span><span class="auth-spinner" aria-hidden="true"></span>
          </button>
        </form>
      {:else}
        {@render errorMessage()}
      {/if}
      <p id="login-confirmation" class="auth-confirmation" role="status" hidden={!confirmation}>{confirmation}</p>
      {#if ssoUrl}
        {#if showForm}<div class="auth-divider"><span>or</span></div>{/if}
        <a class="login-sso" href={ssoUrl} onclick={saveSsoReturn}>{ssoLabel}</a>
      {/if}
      {#if demo}
        <button type="button" class="login-sso" data-demo-member onclick={enterDemo} disabled={Boolean(pending)}>
          Try the demo as a workspace member
        </button>
      {/if}
      <div class="auth-links">
        {#if canJoin}
          {#if openSignup}<a href="/login?view=register">Create an account</a>{/if}
          <a href="/login?view=signup">Sign up or join a workspace</a>
        {:else}
          <a href="/login">Back to sign in</a>
        {/if}
      </div>
    </div>
  </section>
  <Stage />
</main>
