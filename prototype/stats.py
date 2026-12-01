import csv
import new_enc
import random_sample

def days_range(days: int, req_range: tuple[int, int], room_range: tuple[int, int]):
    for req in range(req_range[0], req_range[1]):
        for room in range(room_range[0], room_range[1]):
            random_sample.gen_random_sample(req, room, days)
            slv = new_enc.encode()
            yield (new_enc._var_id - 1, slv.count(0))

def get_data(days: int, req_range: tuple[int, int], room_range: tuple[int, int]):
    vars_data = [[] for _ in range(req_range[1] - req_range[0])]
    clauses_data = [[] for _ in range(req_range[1] - req_range[0])]
    row_size = room_range[1] - room_range[0]
    counter = index = 0
    for n_vars, n_clauses in days_range(50, req_range, room_range):
        vars_data[index].append(n_vars)
        clauses_data[index].append(n_clauses)
        counter = (counter + 1) % row_size
        if counter == 0:
            index += 1
    return (vars_data, clauses_data)

if __name__ == "__main__":
    req_range = room_range = (4, 50)
    vars_data, clauses_data = get_data(50, req_range, room_range)
    with open("data.csv", "w") as csvfile:
        writer = csv.writer(csvfile)
        writer.writerow(["variables"])
        writer.writerows(vars_data)
        writer.writerow(["clauses"])
        writer.writerows(clauses_data)
