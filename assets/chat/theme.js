try {
    const theme = localStorage.getItem('chat-theme') || 'light';
    document.documentElement.dataset.theme = theme === 'system' ? (matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light') : theme;
} catch {}
