"""Pass idf.py's port and baud options to the standalone talk flash target."""
from idf_py_actions.tools import run_target


def action_extensions(base_actions, project_path):
    def talk_flash(target_name, ctx, args):
        # esptool can choose a port after the build target has validated the pack.
        env = {"ESPBAUD": str(args.baud)}
        if args.port:
            env["ESPPORT"] = args.port
        run_target(target_name, args, env)

    return {"actions": {
        "talk-flash": {
            "callback": talk_flash,
            "help": "Build, validate and flash the collection of all talk packs.",
        },
    }}
