try {
    const theme = localStorage.getItem('relay-theme') || 'light';
    document.documentElement.dataset.theme = theme === 'system' ? (matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light') : theme;
} catch {}
