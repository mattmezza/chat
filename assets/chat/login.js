import { returnLocation } from "/assets/chat/navigation.js";

const form = document.querySelector("#login-form");
const search = new URLSearchParams(location.search);
const requested = search.get("next");
const next = returnLocation(requested);
const error = document.querySelector("#login-error");
const confirmation = document.querySelector("#login-confirmation");
const submit = form?.querySelector("button[type=submit]");

function showError(message) {
  if (!error) return;
  error.textContent = message;
  error.hidden = false;
}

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

async function authenticate(intent, data) {
  const response = await fetch("/authenticate/" + intent, {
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

document.querySelector("[data-demo-member]")?.addEventListener("click", async (event) => {
  const button = event.currentTarget;
  button.disabled = true;
  if (error) error.hidden = true;
  try {
    await authenticate("demo-member", {});
    location.replace(next);
  } catch (reason) {
    showError(reason.message);
  } finally {
    button.disabled = false;
  }
});

document.querySelector("a.login-sso")?.addEventListener("click", () => {
  if (requested) {
    try { sessionStorage.setItem("chat-signin-return", next); } catch {}
  }
});

form?.addEventListener("submit", async (event) => {
  event.preventDefault();
  error.hidden = true;
  const intent = form.dataset.intent;
  const data = Object.fromEntries(new FormData(form));
  submit.disabled = true;
  form.setAttribute("aria-busy","true");
  try {
    if (intent === "use-invite") {
      location.replace(joinLocation(data.code));
      return;
    }
    const response = await authenticate(intent, data);
    if (intent.startsWith("request-")) {
      form.hidden = true;
      confirmation.hidden = false;
      confirmation.textContent = intent === "request-reset"
        ? "If an account with that email address can reset its password, a link will arrive shortly."
        : "If that email address can join, a confirmation link will arrive shortly.";
    } else if (intent === "reset") {
      location.replace("/login?updated=1");
    } else {
      location.replace(returnLocation(requested || response.headers.get("X-Chat-Joined")));
    }
  } catch (reason) {
    showError(reason.message);
  } finally {
    submit.disabled = false;
    form.removeAttribute("aria-busy");
  }
});
