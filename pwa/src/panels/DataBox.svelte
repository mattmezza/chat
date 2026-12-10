<script>
  let { title, actions, children } = $props();
</script>
<section class="data-box">
  <div class="box-head"><h2>{title}</h2>{@render actions?.()}</div>
  {@render children?.()}
</section>
