import os


def getuser():
    return os.getlogin()


def getpass(prompt="Password: "):
    os.system("stty -echo")
    try:
        return input(prompt)
    finally:
        os.system("stty echo")
        print()
