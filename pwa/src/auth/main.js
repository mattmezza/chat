import { mount } from "svelte";
import ErrorScreen from "./ErrorScreen.svelte";
import Login from "./Login.svelte";

const target = document.body;
const props = { ...target.dataset };
mount(props.authScreen === "error" ? ErrorScreen : Login, { target, props });
document.querySelector("#error-fallback")?.remove();
