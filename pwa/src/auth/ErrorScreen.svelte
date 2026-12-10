<script>
  let { status, title, description, destination, action } = $props();
</script>

<main class="offline-card error-card">
  <div class="error-brand">
    <span class="brand-mark" aria-hidden="true"></span>
    <span>Super Simple Chat</span>
    <span class="error-status">Error {status}</span>
  </div>
  <h1>{title}</h1>
  <p>{description}</p>
  <a class="primary" href={destination}>{action} <i class="icon i-arrow-right" aria-hidden="true"></i></a>
</main>
