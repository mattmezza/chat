import { returnLocation } from "/assets/chat/navigation.js";

const form = document.querySelector("#login-form");
const error = document.querySelector("#login-error");
const requested = new URLSearchParams(location.search).get("next");
const next = returnLocation(requested);
document.querySelector("[data-demo-member]")?.addEventListener("click", async (event) => {
  const button = event.currentTarget;
  button.disabled = true;
  error.hidden = true;
  try {
    const response = await fetch("/authenticate/demo-member", {
      method: "POST", headers: { "Content-Type": "application/json" }, body: "{}",
    });
    if (!response.ok) throw Error((await response.json()).error);
    location.replace(next);
  } catch (reason) {
    error.textContent = reason.message;
    error.hidden = false;
  } finally {
    button.disabled = false;
  }
});
document.querySelector("a.login-sso")?.addEventListener("click", () => {
  try { sessionStorage.setItem("chat-signin-return", next); } catch {}
});
if (form.elements.invite.value) {
  const existing = document.createElement("button");
  existing.className = "login-sso";
  existing.type = "button";
  existing.textContent = "I already have an account";
  existing.onclick = () => {
    const registering = form.dataset.intent === "register";
    form.dataset.intent = registering ? "login" : "register";
    form.elements.name.required = !registering;
    form.elements.name.closest("label").hidden = registering;
    form.querySelector(".primary").textContent = registering
      ? "Sign in"
      : "Create account";
    existing.textContent = registering
      ? "Create a new account"
      : "I already have an account";
  };
  form.append(existing);
}
form.addEventListener("submit", async (event) => {
  event.preventDefault();
  error.hidden = true;
  form.querySelector(".primary").disabled = true;
  try {
    const response = await fetch("/authenticate/" + form.dataset.intent, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(Object.fromEntries(new FormData(form))),
    });
    if (!response.ok) throw Error((await response.json()).error);
    location.replace(next);
  } catch (reason) {
    error.textContent = reason.message;
    error.hidden = false;
  } finally {
    form.querySelector(".primary").disabled = false;
  }
});
