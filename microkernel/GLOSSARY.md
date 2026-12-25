# Microkernel

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

**Job**

A unit of work with a shared memory guarantee and a lifetime that bounds delegated authority.

**Process**

A running program with its own address space inside a **job**.

**Grant**

An assignment of a capability to a recipient with a defined scope, rights and lifetime.

**Handle**

The name a **process** uses for one of its live **grants**.

**Kernel object kind**

The internal category of a kernel resource, such as a [monitor buffer](../monitor/GLOSSARY.md). A kind conveys no authority over an instance.
