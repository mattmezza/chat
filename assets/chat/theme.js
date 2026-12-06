try {
    document.documentElement.dataset.font = localStorage.getItem('chat-font') || 'default';
    document.documentElement.dataset.radius = localStorage.getItem('chat-radius') || 'medium';
    document.documentElement.dataset.accent = localStorage.getItem('chat-accent') || 'violet';
    document.documentElement.dataset.gradient = localStorage.getItem('chat-gradient') || 'false';
    const theme = localStorage.getItem('chat-theme') || 'light';
    document.documentElement.dataset.theme = theme === 'system' ? (matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light') : theme;
} catch {}
