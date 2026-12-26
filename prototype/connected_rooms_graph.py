from asyncio import new_event_loop
import connected_rooms_enc
import random
import matplotlib.pyplot as plt

MAX_CAPACITY = 1000
def gen_random_sample(num_req: int, num_room: int, days=50):
    connected_rooms_enc.requests = []
    connected_rooms_enc.rooms = []
    connected_rooms_enc._request_id = connected_rooms_enc._var_id = connected_rooms_enc._room_id = 0
    connected_rooms_enc.vars = dict()
    for _ in range(num_req):
        num_people = random.randint(1, MAX_CAPACITY)
        length_of_stay = random.randint(1, days)
        connected_rooms_enc.add_request(num_people, length_of_stay)
    for _ in range(num_room):
        capacity = random.randint(1, MAX_CAPACITY)
        connected_rooms_enc.add_room(capacity)

def measure(num_req, num_room, days):
    random.seed(42)
    gen_random_sample(num_req, num_room, days)

    slv = connected_rooms_enc.encode()
    return len(connected_rooms_enc.vars), slv.count(0)

def plot_sweep(x_values, fixed_value, sweep_name, x_label):
    variables = []
    clauses = []

    for value in x_values:
        args = {
            "num_req": fixed_value["num_req"],
            "num_room": fixed_value["num_room"],
            "days": fixed_value["days"],
        }
        args[sweep_name] = value

        var_count, clause_count = measure(**args)
        variables.append(var_count)
        clauses.append(clause_count)

    for counts, title, y_label in [
        (variables, "Variables", "Number of variables"),
        (clauses, "Clauses", "Number of clauses"),
    ]:
        fig, ax = plt.subplots()
        ax.plot(x_values, counts, marker="o")
        ax.set_xlabel(x_label)
        ax.set_ylabel(y_label)
        ax.set_title(f"{title} by {x_label.lower()}")
        ax.grid(True)
        fig.tight_layout()

if __name__ == "__main__":
    baseline = {
        "num_req": 10,
        "num_room": 10,
        "days": 10,
    }

    plot_sweep(
        range(1, 31),
        baseline,
        sweep_name="num_req",
        x_label="Number of requests",
    )
    plot_sweep(
        range(1, 31),
        baseline,
        sweep_name="num_room",
        x_label="Number of rooms",
    )
    plot_sweep(
        range(1, 31),
        baseline,
        sweep_name="days",
        x_label="Number of days",
    )

    plt.show()
