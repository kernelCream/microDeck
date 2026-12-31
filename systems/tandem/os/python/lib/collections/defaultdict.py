class defaultdict(dict):
    def __init__(self, default_factory=None, *a, **k):
        super().__init__(*a, **k)
        self.default_factory = default_factory

    def __getitem__(self, k):
        try:
            return super().__getitem__(k)
        except KeyError:
            if self.default_factory is None:
                raise
            v = self.default_factory()
            super().__setitem__(k, v)
            return v
