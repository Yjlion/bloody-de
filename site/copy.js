for (const b of document.querySelectorAll(".copy")) {
  if (!navigator.clipboard) break;
  const label = b.textContent;
  b.hidden = false;
  document.documentElement.classList.add("js");
  b.addEventListener("click", async () => {
    await navigator.clipboard.writeText(b.parentElement.querySelector("code").textContent + "\n");
    b.textContent = b.dataset.done;
    setTimeout(() => { b.textContent = label; }, 1500);
  });
}
