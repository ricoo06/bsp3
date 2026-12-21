# Ideas

## Project justification
The industry standard for implementing booking systems consists in mixed-integer
programming. SAT solving is also used sometimes. We wish to implement ahead-of-
time booking for large numbers of rooms and requests. Every request needs to
be satisfied.

Some are too large to be encoded in a single SAT formula: their constraints
exceed the expressive capacity of a boolean formula. Problems cannot simply be
ignored, so what do we do?

## Work distribution in the student group
We split the workload the following way:
Samuel tried new encodings and measured the growth of the problem in terms of
variables and clauses.
Adrien implemented them in C++ for use with CaDiCaL.

## Incremental SAT Solving
We encode only the top level of the problem, i.e. the halting condition, here
expressed as every request being satisfied. The solver tries different
assignments for variables. We can guide the solver by excluding families
of assignments based on external constraints which we do not directly
encode inside the initial formula.
