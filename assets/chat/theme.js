try {
    document.documentElement.dataset.font = localStorage.getItem('chat-font') || 'default';
    document.documentElement.dataset.accent = localStorage.getItem('chat-accent') || 'violet';
    const theme = localStorage.getItem('chat-theme') || 'light';
    document.documentElement.dataset.theme = theme === 'system' ? (matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light') : theme;
} catch {}
