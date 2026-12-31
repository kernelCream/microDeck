# input() edits its line and keeps a history by itself; scripts import this to ask for that.
def _nothing(*a):
    pass


parse_and_bind = set_completer = set_completer_delims = read_history_file = write_history_file = set_history_length = add_history = clear_history = _nothing


def get_current_history_length():
    return 0
