/* ============================================================
   DozNix website scripts
   Edit SHOP below to change project contact information.
   ============================================================ */
"use strict";

const SHOP = {
  productName: "DozNix Home Unit",
  price: 5000,
  maxQty: 10,
  whatsapp: "923090787693",
  email: "asad.mechtro@gmail.com",
  payAccountName: "Asad Ullah",
  payAccountTail: "7693"
};

const $ = (id) => document.getElementById(id);
const store = {
  get(k){ try { return localStorage.getItem(k); } catch(e){ return null; } },
  set(k,v){ try { localStorage.setItem(k,v); } catch(e){} }
};

/* Navigation */
const menuBtn = $("menuBtn");
const nav = $("nav");
if (menuBtn && nav) {
  menuBtn.addEventListener("click", () => {
    const open = nav.classList.toggle("open");
    menuBtn.setAttribute("aria-expanded", String(open));
    menuBtn.setAttribute("aria-label", open ? "Close navigation" : "Open navigation");
  });
  nav.querySelectorAll("a").forEach(a => a.addEventListener("click", () => {
    nav.classList.remove("open");
    menuBtn.setAttribute("aria-expanded", "false");
    menuBtn.setAttribute("aria-label", "Open navigation");
  }));
}
if ("IntersectionObserver" in window && nav) {
  const links = [...nav.querySelectorAll("a[href^='#']:not(.btn)")];
  const sections = links.map(link => document.querySelector(link.getAttribute("href"))).filter(Boolean);
  const observer = new IntersectionObserver(entries => {
    entries.forEach(entry => {
      if (entry.isIntersecting) links.forEach(link =>
        link.classList.toggle("active", link.getAttribute("href") === "#" + entry.target.id));
    });
  }, {rootMargin:"-42% 0px -50% 0px"});
  sections.forEach(section => observer.observe(section));
}
if ($("year")) $("year").textContent = new Date().getFullYear();

/* Contact links */
if ($("waChat")) {
  $("waChat").href = "https://wa.me/" + SHOP.whatsapp + "?text=" +
    encodeURIComponent("Hello DozNix! I would like to know more about the project.");
  $("waChat").target = "_blank";
  $("waChat").rel = "noopener noreferrer";
}
if ($("mailUs")) $("mailUs").href = "mailto:" + SHOP.email +
  "?subject=" + encodeURIComponent("DozNix project enquiry");
if ($("contactEmail")) $("contactEmail").textContent = SHOP.email;

/* Interactive hardware explorer */
const parts = {
  esp: {
    title:"ESP32-S3 controller",
    description:"The brain of DozNix. It coordinates the schedule, drives the motor and servo, reads the tray sensor, runs the OLED and serves the local Control Center website.",
    role:"Central control", note:"Runs the prototype logic", category:"CONTROL / COMPUTE"
  },
  rtc: {
    title:"DS1302 real-time clock",
    description:"Provides a time reference for scheduled reminders. The clock module is intended to retain time when the main controller is powered down, subject to its backup-cell setup.",
    role:"Timekeeping", note:"Schedule reference", category:"TIME / SCHEDULING"
  },
  motor: {
    title:"28BYJ-48 stepper motor",
    description:"The stepper motor turns the six-compartment carousel through its driver board. The prototype requires correct homing/alignment and careful step calibration; open-loop stepping alone cannot prove the carousel reached its intended position.",
    role:"Carousel positioning", note:"28BYJ-48 stepper", category:"MOTION / POSITIONING"
  },
  gate: {
    title:"Gate servo",
    description:"A hobby servo pulls a thread to open a hinged flap. A spring or elastic return closes the flap. In the current prototype concept, the gate is not independently position-sensed, so the user confirmation step must not be described as automatic verification.",
    role:"Dose release mechanism", note:"Human confirmation required", category:"MOTION / RELEASE"
  },
  sensor: {
    title:"Tray sensor",
    description:"An ultrasonic distance sensor can be used to detect a change in the collection-tray area. It provides an indication of tray presence or distance, not proof that a particular medicine was collected or swallowed.",
    role:"Collection-area feedback", note:"Sensor reading is indicative", category:"SENSING / FEEDBACK"
  },
  display: {
    title:"OLED interface",
    description:"The 0.96-inch 128×64 I²C OLED displays the local menu and device information. Physical buttons provide a direct way to navigate and confirm menu actions.",
    role:"Local user interface", note:"128 × 64 I²C display", category:"INTERFACE / DISPLAY"
  },
  driver: {
    title:"ULN2003 motor driver",
    description:"The ULN2003 driver board switches the stepper motor coils under ESP32 control. The motor must be powered from a suitable external supply with a shared ground to the controller.",
    role:"Motor coil switching", note:"External motor supply", category:"POWER / DRIVE"
  }
};

const partTabs = [...document.querySelectorAll(".part-tab")];
partTabs.forEach(tab => {
  tab.addEventListener("click", () => {
    const part = parts[tab.dataset.part];
    if (!part) return;
    partTabs.forEach(item => {
      const selected = item === tab;
      item.classList.toggle("on", selected);
      item.setAttribute("aria-selected", String(selected));
    });
    $("partTitle").textContent = part.title;
    $("partDescription").textContent = part.description;
    $("partRole").textContent = part.role;
    $("partNote").textContent = part.note;
    document.querySelector("#partDetail .eyebrow").textContent = part.category;
  });
});

/* Close the mobile menu if the viewport becomes desktop-sized. */
window.addEventListener("resize", () => {
  if (window.innerWidth > 900 && nav && menuBtn) {
    nav.classList.remove("open");
    menuBtn.setAttribute("aria-expanded", "false");
  }
});
